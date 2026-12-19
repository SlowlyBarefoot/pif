// SPDX-License-Identifier: BSD-3-Clause
#include "monitor/pif_collect_signal.h"
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	#include "core/pif_log.h"
#endif

#include <string.h>

// Signal collection as a VCD file for debugging and monitoring. With PIF_COLLECT_SIGNAL_NO_VCD only the
// backend is left.

#ifdef PIF_COLLECT_SIGNAL

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

#define PIF_COLLECT_SIGNAL_TRANSFER_PERIOD_1MS	20

// A record of CSM_BUFFER: time (4 bytes), channel index (2 bytes) and value (4 bytes).
#define CS_RECORD_SIZE		10
#define CS_INDEX_END		0xFFFF		// Record of the end of a capture

// Longest line but a $var line, whose name is cut to fit: "#<time>\n" followed by a 32 bit vector.
#define CS_LINE_SIZE		64

#endif	// PIF_COLLECT_SIGNAL_NO_VCD


typedef enum EnPifCollectSignalStep
{
	CS_STEP_IDLE		= 0,
	CS_STEP_COLLECT		= 1,
	CS_STEP_PRINT		= 2
} PifCollectSignalStep;

typedef enum EnPifCollectSignalChannelState
{
	CS_CH_DETACHED		= 0,
	CS_CH_ATTACHED		= 1,
	CS_CH_CAPTURE		= 2		// Added before the last start, so it is in the header
} PifCollectSignalChannelState;

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

// Lines of the header in order. CS_HS_VAR and CS_HS_DUMPVALUE take one line per channel.
typedef enum EnPifCollectSignalHeaderStage
{
	CS_HS_DATE				= 0,
	CS_HS_VERSION,
	CS_HS_DROP,
	CS_HS_TIMESCALE,
	CS_HS_SCOPE,
	CS_HS_VAR,
	CS_HS_UPSCOPE,
	CS_HS_ENDDEF,
	CS_HS_TIME0,
	CS_HS_DUMPVARS,
	CS_HS_DUMPVALUE,
	CS_HS_DUMPEND,
	CS_HS_DONE
} PifCollectSignalHeaderStage;

#endif	// PIF_COLLECT_SIGNAL_NO_VCD


typedef struct StPifCollectSignal
{
	const char *p_module_name;
	PifCollectSignalStep step;
	PifCollectSignalChannel *p_head;
	const PifCollectSignalBackend *p_backend;	// Takes the captures instead of the VCD output when set
	PifContext *p_backend_context;
	const PifCollectSignalSource *p_source;		// Table of pifCollectSignal_Init()
	uint8_t source_count;
	uint8_t adding;								// Source whose signal is being added, numbered from 1, or 0
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	PifCollectSignalScale scale;
	PifCollectSignalMethod method;
	PifCollectSignalOverflow overflow;
	PifTask *p_task;
	uint32_t transfer_period_1us;
	// One buffer per core (docs/specs/pif-multicore.md 7.1). _putRecord() was built for a single
	// writer: it moves the tail itself when the buffer is full, which a second writer would race.
	// Replicating it makes every buffer single writer again and the transfer merges them by time.
	PifRingBuffer buffer[PIF_CORE_COUNT];
	uint32_t drop_count[PIF_CORE_COUNT];
	PifDateTime start_datetime;
	uint32_t start_time;
	uint32_t base_time;				// Time the values of $dumpvars hold from
	uint32_t last_time;				// Time of the last "#" line printed

	// Position of the transfer task
	uint8_t stage;					// PifCollectSignalHeaderStage
	BOOL retry;
	PifCollectSignalChannel *p_cursor;
#endif
} PifCollectSignal;


static PifCollectSignal s_collect_signal;


static uint32_t _maskValue(const PifCollectSignalChannel *p_channel, uint32_t value)
{
	if (p_channel->_var_type != CSVT_REAL && p_channel->_width && p_channel->_width < 32) {
		value &= (1UL << p_channel->_width) - 1;
	}
	return value;
}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

// Changes lost on every core together. Each core counts its own, so nothing is written twice (7.1).
static uint32_t _dropTotal()
{
	uint32_t total = 0UL;
	uint8_t core;

	for (core = 0; core < PIF_CORE_COUNT; core++) total += s_collect_signal.drop_count[core];
	return total;
}

static uint32_t _getTime()
{
	switch (s_collect_signal.scale) {
	case CSS_1S:
		return pif_timer1sec;

	case CSS_1US:
		return (*pif_act_timer1us)();

	default:
		return pif_cumulative_timer1ms;
	}
}

// VCD identifier of a channel: base 94 digits of the printable characters '!' to '~'.
static int _formatCode(char *p_buffer, uint16_t index)
{
	int len = 0;

	do {
		p_buffer[len++] = '!' + index % 94;
		index /= 94;
	} while (index);
	p_buffer[len] = 0;
	return len;
}

static int _formatTime(char *p_buffer, uint32_t time, uint32_t *p_last_time)
{
	int len = 0;

	if (time == *p_last_time) return 0;
	*p_last_time = time;

	p_buffer[len++] = '#';
	len += pif_DecToString(p_buffer + len, time, 0);
	p_buffer[len++] = '\n';
	p_buffer[len] = 0;
	return len;
}

static int _formatValue(char *p_buffer, const PifCollectSignalChannel *p_channel, uint32_t value)
{
	int len = 0;
	float real;

	if (p_channel->_var_type == CSVT_REAL) {
		memcpy(&real, &value, sizeof(real));
		p_buffer[len++] = 'r';
		len += pif_FloatToString(p_buffer + len, real, 0);
		p_buffer[len++] = ' ';
	}
	else if (p_channel->_width == 1) {
		p_buffer[len++] = '0' + (value & 1);
	}
	else {
		p_buffer[len++] = 'b';
		len += pif_BinToString(p_buffer + len, value, 0);
		p_buffer[len++] = ' ';
	}
	len += _formatCode(p_buffer + len, p_channel->__index);
	p_buffer[len++] = '\n';
	p_buffer[len] = 0;
	return len;
}

static PifCollectSignalChannel *_findCapture(uint16_t index)
{
	PifCollectSignalChannel *p_channel = s_collect_signal.p_head;

	while (p_channel) {
		if (p_channel->__state == CS_CH_CAPTURE && p_channel->__index == index) break;
		p_channel = p_channel->__p_next;
	}
	return p_channel;
}

static PifCollectSignalChannel *_nextCapture(PifCollectSignalChannel *p_channel)
{
	while (p_channel && p_channel->__state != CS_CH_CAPTURE) p_channel = p_channel->__p_next;
	return p_channel;
}

// Formats the header line at *p_stage and *pp_cursor and moves them past it. Returns the length
// of the line, which is 0 for a stage that has nothing to print.
static int _formatHeader(char *p_buffer, size_t size, uint8_t *p_stage, PifCollectSignalChannel **pp_cursor)
{
	static const char *kVarType[] = { "integer", "real", "reg", "wire" };
	static const char *kTimeScale[] = { "1s", "1ms", "1us" };
	PifCollectSignal *p_cs = &s_collect_signal;
	PifCollectSignalChannel *p_channel;
	char code[4];
	char tail[16];

	p_buffer[0] = 0;
	switch (*p_stage) {
	case CS_HS_DATE:
		pif_Printf(p_buffer, size, "$date %s %u, %u %2u:%2u:%2u $end\n",
				kPifMonth3[(p_cs->start_datetime.month + 11) % 12], p_cs->start_datetime.day,
				2000 + p_cs->start_datetime.year, p_cs->start_datetime.hour,
				p_cs->start_datetime.minute, p_cs->start_datetime.second);
		break;

	case CS_HS_VERSION:
		pif_Printf(p_buffer, size, "$version PIF %u.%u.%u $end\n", PIF_VERSION_MAJOR, PIF_VERSION_MINOR,
				PIF_VERSION_PATCH);
		break;

	case CS_HS_DROP:
		// A loss has to show in what the dump says, not only in a counter the firmware keeps (5.7).
		// Summing the cores is enough for the comment; which core lost them is in _GetDropCount().
		if (_dropTotal()) {
			pif_Printf(p_buffer, size, "$comment %lu %s changes dropped, buffer full $end\n",
					(unsigned long)_dropTotal(), p_cs->overflow == CSO_KEEP_FIRST ? "later" : "earlier");
		}
		break;

	case CS_HS_TIMESCALE:
		pif_Printf(p_buffer, size, "$timescale %s $end\n", kTimeScale[p_cs->scale]);
		break;

	case CS_HS_SCOPE:
		pif_Printf(p_buffer, size, "$scope module %s $end\n", p_cs->p_module_name);
		break;

	case CS_HS_VAR:
	case CS_HS_DUMPVALUE:
		p_channel = _nextCapture(*pp_cursor);
		if (!p_channel) break;
		*pp_cursor = p_channel->__p_next;

		if (*p_stage == CS_HS_DUMPVALUE) return _formatValue(p_buffer, p_channel, p_channel->__start_value);

		// The tail goes first, so that a name too long for the line is what gets cut.
		if (p_channel->_var_type != CSVT_REAL && p_channel->_width > 1) {
			pif_Printf(tail, sizeof(tail), "[%u:0] $end\n", p_channel->_width - 1);
		}
		else {
			strcpy(tail, " $end\n");
		}
		_formatCode(code, p_channel->__index);
		if (p_channel->__source) {
			pif_Printf(p_buffer, size - strlen(tail), "$var %s %u %s %s", kVarType[p_channel->_var_type],
					p_channel->_width, code, p_cs->p_source[p_channel->__source - 1].p_name);
		}
		else if (p_channel->_id == PIF_ID_AUTO) {
			pif_Printf(p_buffer, size - strlen(tail), "$var %s %u %s %s", kVarType[p_channel->_var_type],
					p_channel->_width, code, p_channel->_name);
		}
		else {
			pif_Printf(p_buffer, size - strlen(tail), "$var %s %u %s %s_%x", kVarType[p_channel->_var_type],
					p_channel->_width, code, p_channel->_name, p_channel->_id);
		}
		strcat(p_buffer, tail);
		return strlen(p_buffer);

	case CS_HS_UPSCOPE:
		pif_Printf(p_buffer, size, "$upscope $end\n");
		break;

	case CS_HS_ENDDEF:
		pif_Printf(p_buffer, size, "$enddefinitions $end\n");
		break;

	case CS_HS_TIME0:
		pif_Printf(p_buffer, size, "#%lu\n", (unsigned long)p_cs->base_time);
		break;

	case CS_HS_DUMPVARS:
		pif_Printf(p_buffer, size, "$dumpvars\n");
		break;

	case CS_HS_DUMPEND:
		pif_Printf(p_buffer, size, "$end\n");
		break;

	default:
		return 0;
	}

	(*p_stage)++;
	*pp_cursor = p_cs->p_head;
	return strlen(p_buffer);
}

static int _formatRecord(char *p_buffer, const uint8_t *p_record, uint32_t *p_last_time)
{
	PifCollectSignalChannel *p_channel;
	uint32_t time, value;
	uint16_t index;
	int len;

	memcpy(&time, p_record, 4);
	memcpy(&index, p_record + 4, 2);
	memcpy(&value, p_record + 6, 4);

	len = _formatTime(p_buffer, time, p_last_time);
	if (index != CS_INDEX_END) {
		// A channel removed since the capture has no $var line, so its changes are left out.
		p_channel = _findCapture(index);
		if (p_channel) len += _formatValue(p_buffer + len, p_channel, value);
	}
	p_buffer[len] = 0;
	return len;
}

// Drops the oldest record. Its value becomes the initial value of its channel and its time the
// time of $dumpvars, so the dump stays true from there on and only shows less of the past.
// The core it is called on drops from its own buffer only, which is what makes the writer the only
// one to move that tail again (multicore 7.1).
static void _dropOldest(uint8_t core)
{
	PifCollectSignalChannel *p_channel;
	uint8_t record[CS_RECORD_SIZE];
	uint32_t value;
	uint16_t index;

	pifRingBuffer_CopyToArray(record, CS_RECORD_SIZE, &s_collect_signal.buffer[core], 0);
	pifRingBuffer_Remove(&s_collect_signal.buffer[core], CS_RECORD_SIZE);

	memcpy(&s_collect_signal.base_time, record, 4);
	memcpy(&index, record + 4, 2);
	memcpy(&value, record + 6, 4);
	p_channel = _findCapture(index);
	if (p_channel) p_channel->__start_value = value;
	s_collect_signal.drop_count[core]++;
}

static void _putRecord(uint16_t index, uint32_t value)
{
	// The one line that makes pifCollectSignal_Put() safe from any core: every writer takes the
	// buffer of the core it runs on, and no caller has to know which core that is (7.1).
	uint8_t core = PIF_CORE_ID();
	PifRingBuffer *p_buffer = &s_collect_signal.buffer[core];
	uint8_t record[CS_RECORD_SIZE];
	uint32_t time = _getTime() - s_collect_signal.start_time;

	if (s_collect_signal.overflow == CSO_KEEP_LAST) {
		while (pifRingBuffer_GetRemainSize(p_buffer) < CS_RECORD_SIZE) _dropOldest(core);
	}
	// The room of one record is kept for the end of the capture, so the dump always ends at the
	// time of pifCollectSignal_Stop().
	else if (pifRingBuffer_GetRemainSize(p_buffer) < (index == CS_INDEX_END ? 1 : 2) * CS_RECORD_SIZE) {
		s_collect_signal.drop_count[core]++;
		return;
	}

	memcpy(record, &time, 4);
	memcpy(record + 4, &index, 2);
	memcpy(record + 6, &value, 4);
	pifRingBuffer_PutData(p_buffer, record, CS_RECORD_SIZE);
	PIF_MEM_BARRIER();
}

static BOOL _isEmptyAll(const PifCollectSignal *p_cs)
{
	uint8_t core;

	for (core = 0; core < PIF_CORE_COUNT; core++) {
		if (!pifRingBuffer_IsEmpty((PifRingBuffer *)&p_cs->buffer[core])) return FALSE;
	}
	return TRUE;
}

// Takes the oldest record still unread across the buffers of the cores and says which core it came
// from. The VCD needs its "#time" lines to climb, so taking turns between the buffers would break
// the file; the oldest of the heads is the only order that holds (multicore 7.1).
//
// It stops as soon as any core has nothing left, because a record older than the one in hand may
// still be on its way there. That is the watermark, and it is why a core that has no signal change
// to report has to leave a mark of its own now and then: without it the quiet core holds the dump of
// the others back. The times compare at all only because the 1 us source is shared (3.1).
static BOOL _peekOldest(uint8_t *p_record, const uint16_t *p_fill, const uint16_t *p_used, uint8_t *p_core)
{
#if PIF_CORE_COUNT == 1
	if (p_used[0] >= p_fill[0]) return FALSE;
	pifRingBuffer_CopyToArray(p_record, CS_RECORD_SIZE, &s_collect_signal.buffer[0], p_used[0]);
	*p_core = 0;
	return TRUE;
#else
	uint8_t record[CS_RECORD_SIZE];
	uint32_t best_time = 0UL;
	uint32_t time;
	uint8_t best = PIF_CORE_COUNT;
	uint8_t core;

	// The merge runs in CS_STEP_PRINT, with the capture already stopped, so every buffer holds all
	// it ever will: a core dry here has nothing left to report and is passed over. A live merge
	// would have to hold for it instead, to keep an older record from arriving after a newer one
	// was printed; holding here would simply never end.
	for (core = 0; core < PIF_CORE_COUNT; core++) {
		if (p_used[core] >= p_fill[core]) continue;

		pifRingBuffer_CopyToArray(record, CS_RECORD_SIZE, &s_collect_signal.buffer[core], p_used[core]);
		memcpy(&time, record, 4);
		// Times run from start_time and the capture is far shorter than a wrap, so they compare
		// directly; a subtraction would be the answer if that ever stopped being true.
		if (best >= PIF_CORE_COUNT || time < best_time) {
			best_time = time;
			best = core;
			memcpy(p_record, record, CS_RECORD_SIZE);
		}
	}

	if (best >= PIF_CORE_COUNT) return FALSE;
	*p_core = best;
	return TRUE;
#endif
}

static uint32_t _doTask(PifTask *p_task)
{
	PifCollectSignal *p_cs = &s_collect_signal;
	char text[PIF_COLLECT_SIGNAL_TEXT_SIZE + CS_LINE_SIZE];
	uint8_t record[CS_RECORD_SIZE];
	uint8_t stage = p_cs->stage;
	PifCollectSignalChannel *p_cursor = p_cs->p_cursor;
	uint32_t last_time = p_cs->last_time;
	uint32_t drop_count;
	uint16_t fill[PIF_CORE_COUNT];
	uint16_t used[PIF_CORE_COUNT];
	uint16_t total_used = 0;
	uint8_t core;
	size_t len = 0;

	for (core = 0; core < PIF_CORE_COUNT; core++) {
		fill[core] = pifRingBuffer_GetFillSize(&p_cs->buffer[core]);
		used[core] = 0;
	}

	if (p_cs->step != CS_STEP_PRINT) {
		pifTask_Pause(p_task);
		return 0;
	}

	// After a pass that did not fit in the log, one line at a time, so that a small transmit
	// buffer still gets through.
	text[0] = 0;
	while (!len || (!p_cs->retry && len < PIF_COLLECT_SIGNAL_TEXT_SIZE)) {
		if (stage < CS_HS_DONE) {
			len += _formatHeader(text + len, sizeof(text) - len, &stage, &p_cursor);
		}
		else if (_peekOldest(record, fill, used, &core)) {
			used[core] += CS_RECORD_SIZE;
			total_used += CS_RECORD_SIZE;
			len += _formatRecord(text + len, record, &last_time);
		}
		else {
			break;
		}
	}

	if (len) {
		// pifLog drops a whole line it has no room for, so the same text is tried again on the
		// next pass and nothing of the dump is lost.
		drop_count = pifLog_DropCount();
		pifLog_Print(LT_VCD, text);
		if (pifLog_DropCount() != drop_count) {
			p_cs->retry = TRUE;
			return 0;
		}
	}

	p_cs->retry = FALSE;
	p_cs->stage = stage;
	p_cs->p_cursor = p_cursor;
	p_cs->last_time = last_time;
	// Only now that the text is out does each buffer give up what was taken from it, so a pass that
	// could not be printed is retried from exactly where it was.
	if (total_used) {
		for (core = 0; core < PIF_CORE_COUNT; core++) {
			if (used[core]) pifRingBuffer_Remove(&p_cs->buffer[core], used[core]);
		}
	}

	if (stage >= CS_HS_DONE && _isEmptyAll(p_cs)) {
		pifTask_Pause(p_task);
		p_cs->step = CS_STEP_IDLE;
		pifLog_Enable();
	}
	return 0;
}

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

static void _detachAll()
{
	PifCollectSignalChannel *p_channel = s_collect_signal.p_head;
	PifCollectSignalChannel *p_next;

	while (p_channel) {
		p_next = p_channel->__p_next;
		p_channel->__state = CS_CH_DETACHED;
		p_channel->__source = 0;
		p_channel->__p_next = NULL;
		p_channel = p_next;
	}
	s_collect_signal.p_head = NULL;
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	s_collect_signal.p_cursor = NULL;
#endif
}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

static BOOL _initBuffer(const char *p_task_name)
{
	uint8_t core;

#if PIF_CORE_COUNT > 1
	// The consumer is PIF_COLLECT_SIGNAL_CORE's, the way the log belongs to PIF_LOG_CORE (7.1, 7.2). Any
	// core may put changes in, and each puts them in a buffer of its own; this one takes them out. The
	// task is made here and owned by the core that makes it, and pifCollectSignal_Clear() has to reach it
	// again later, so the call is refused rather than quietly leaving the consumer on the wrong core.
	if (PIF_CORE_ID() != PIF_COLLECT_SIGNAL_CORE) {
		pif_error = E_WRONG_CORE;
		return FALSE;
	}
#endif

	// Room for one change and the end of a capture at least, on every core's share of it.
	for (core = 0; core < PIF_CORE_COUNT; core++) {
		if (pifRingBuffer_GetRemainSize(&s_collect_signal.buffer[core]) < 2 * CS_RECORD_SIZE) {
			pif_error = E_INVALID_PARAM;
			return FALSE;
		}
		pifRingBuffer_SetName(&s_collect_signal.buffer[core], "CollectSignal");
	}
	s_collect_signal.method = CSM_BUFFER;

	s_collect_signal.transfer_period_1us = PIF_COLLECT_SIGNAL_TRANSFER_PERIOD_1MS * 1000UL;
	s_collect_signal.p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, s_collect_signal.transfer_period_1us,
			_doTask, &s_collect_signal, FALSE);
	if (!s_collect_signal.p_task) return FALSE;
	s_collect_signal.p_task->name = p_task_name;
	return TRUE;
}

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

static void _init(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count)
{
	_detachAll();
	memset(&s_collect_signal, 0, sizeof(PifCollectSignal));

	s_collect_signal.p_module_name = p_module_name;
	if (p_source) {
		s_collect_signal.p_source = p_source;
		s_collect_signal.source_count = count;
	}
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	s_collect_signal.scale = CSS_1MS;
	s_collect_signal.method = CSM_LOG;
#endif
}

// The sources with enable, in the order of the table. One that fails leaves the others added.
static BOOL _addSources()
{
	BOOL ok = TRUE;
	uint8_t i;

	for (i = 0; i < s_collect_signal.source_count; i++) {
		if (s_collect_signal.p_source[i].enable && !pifCollectSignal_EnableSource(i, TRUE)) ok = FALSE;
	}
	return ok;
}

BOOL pifCollectSignal_Init(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count)
{
	_init(p_module_name, p_source, count);
	return _addSources();
}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

BOOL pifCollectSignal_InitHeap(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count,
		uint16_t size)
{
	_init(p_module_name, p_source, count);

	// The size the caller gives is the whole of it; the cores share it out (7.1). Keeping the total
	// the same is what lets a port go multicore without finding a new number for this.
	for (uint8_t core = 0; core < PIF_CORE_COUNT; core++) {
		if (!pifRingBuffer_InitHeap(&s_collect_signal.buffer[core], PIF_ID_AUTO,
				size / PIF_CORE_COUNT)) goto fail;
	}
	if (!_initBuffer("CollectSignalHeap")) goto fail;
	return _addSources();

fail:
	pifCollectSignal_Clear();
	return FALSE;
}

BOOL pifCollectSignal_InitStatic(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count,
		uint16_t size, uint8_t *p_buffer)
{
	_init(p_module_name, p_source, count);

	for (uint8_t core = 0; core < PIF_CORE_COUNT; core++) {
		if (!pifRingBuffer_InitStatic(&s_collect_signal.buffer[core], PIF_ID_AUTO, size / PIF_CORE_COUNT,
				p_buffer + core * (size / PIF_CORE_COUNT))) goto fail;
	}
	if (!_initBuffer("CollectSignalStatic")) goto fail;
	return _addSources();

fail:
	pifCollectSignal_Clear();
	return FALSE;
}

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

void pifCollectSignal_Clear()
{
	if (s_collect_signal.step == CS_STEP_COLLECT && s_collect_signal.p_backend) {
		(*s_collect_signal.p_backend->evt_stop)(s_collect_signal.p_backend_context);
	}
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	// Only these two hold the other log output back.
	else if (s_collect_signal.step == CS_STEP_PRINT ||
			(s_collect_signal.step == CS_STEP_COLLECT && s_collect_signal.method == CSM_LOG)) {
		pifLog_Enable();
	}
#endif
	s_collect_signal.step = CS_STEP_IDLE;

#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	if (s_collect_signal.p_task) {
		pifTaskManager_Remove(s_collect_signal.p_task);
		s_collect_signal.p_task = NULL;
	}
	for (uint8_t core = 0; core < PIF_CORE_COUNT; core++) pifRingBuffer_Clear(&s_collect_signal.buffer[core]);
	s_collect_signal.method = CSM_LOG;
#endif
	s_collect_signal.p_backend = NULL;
	s_collect_signal.p_backend_context = NULL;
	_detachAll();
	s_collect_signal.p_source = NULL;
	s_collect_signal.source_count = 0;
}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

uint32_t pifCollectSignal_GetTransferPeriod()
{
	return s_collect_signal.transfer_period_1us;
}

BOOL pifCollectSignal_SetTransferPeriod(uint16_t period1ms)
{
	if (!period1ms) {
        pif_error = E_INVALID_PARAM;
        return FALSE;
	}

	s_collect_signal.transfer_period_1us = period1ms * 1000UL;
    if (s_collect_signal.p_task) pifTask_ChangePeriod(s_collect_signal.p_task, s_collect_signal.transfer_period_1us);
	return TRUE;
}

BOOL pifCollectSignal_ChangeScale(PifCollectSignalScale scale)
{
	if (s_collect_signal.step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	if (scale > CSS_1US) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	s_collect_signal.scale = scale;
	return TRUE;
}

BOOL pifCollectSignal_ChangeMethod(PifCollectSignalMethod method)
{
	if (s_collect_signal.step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	if (method > CSM_BUFFER) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (method == CSM_BUFFER && !s_collect_signal.p_task) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	s_collect_signal.method = method;
	return TRUE;
}

BOOL pifCollectSignal_ChangeOverflow(PifCollectSignalOverflow overflow)
{
	if (s_collect_signal.step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	if (overflow > CSO_KEEP_LAST) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	s_collect_signal.overflow = overflow;
	return TRUE;
}

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

BOOL pifCollectSignal_AddChannel(PifCollectSignalChannel *p_channel, const char *p_name, PifId id,
		PifCollectSignalVarType var_type, uint8_t width, uint32_t initial_value)
{
	PifCollectSignalChannel **pp_link;

	if (!p_channel || !p_name || strlen(p_name) >= PIF_COLLECT_SIGNAL_NAME_SIZE || var_type > CSVT_WIRE ||
			(var_type != CSVT_REAL && (!width || width > 32))) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (p_channel->__state != CS_CH_DETACHED) {
		// A source names a channel added before it too.
		if (s_collect_signal.adding) p_channel->__source = s_collect_signal.adding;
		return TRUE;
	}

	strcpy(p_channel->_name, p_name);
	p_channel->_id = id;
	p_channel->_var_type = var_type;
	p_channel->_width = var_type == CSVT_REAL ? 64 : width;
	p_channel->_value = _maskValue(p_channel, initial_value);
	p_channel->__state = CS_CH_ATTACHED;
	p_channel->__source = s_collect_signal.adding;
	p_channel->__p_next = NULL;

	// At the end, so the dump lists the channels in the order they were added.
	pp_link = &s_collect_signal.p_head;
	while (*pp_link) pp_link = &(*pp_link)->__p_next;
	*pp_link = p_channel;
	return TRUE;
}

void pifCollectSignal_RemoveChannel(PifCollectSignalChannel *p_channel)
{
	PifCollectSignalChannel **pp_link;

	if (!p_channel || p_channel->__state == CS_CH_DETACHED) return;

	pp_link = &s_collect_signal.p_head;
	while (*pp_link && *pp_link != p_channel) pp_link = &(*pp_link)->__p_next;
	if (*pp_link) *pp_link = p_channel->__p_next;

#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	// The transfer task may be in the middle of the header.
	if (s_collect_signal.p_cursor == p_channel) s_collect_signal.p_cursor = p_channel->__p_next;
#endif

	p_channel->__state = CS_CH_DETACHED;
	p_channel->__p_next = NULL;
}

BOOL pifCollectSignal_EnableSource(uint8_t index, BOOL enable)
{
	const PifCollectSignalSource *p_source;
	BOOL ok;

	if (index >= s_collect_signal.source_count || !s_collect_signal.p_source[index].act_enable) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	p_source = &s_collect_signal.p_source[index];

	// The channels act_enable adds take the number of the source from pifCollectSignal_AddChannel().
	s_collect_signal.adding = index + 1;
	ok = (*p_source->act_enable)(p_source, enable);
	s_collect_signal.adding = 0;
	return ok;
}

BOOL pifCollectSignal_IsSourceEnabled(uint8_t index)
{
	const PifCollectSignalChannel *p_channel;

	for (p_channel = s_collect_signal.p_head; p_channel; p_channel = p_channel->__p_next) {
		if (p_channel->__source == index + 1) return TRUE;
	}
	return FALSE;
}

const PifCollectSignalSource *pifCollectSignal_GetSource(const PifCollectSignalChannel *p_channel)
{
	if (!p_channel || !p_channel->__source) return NULL;
	return &s_collect_signal.p_source[p_channel->__source - 1];
}

BOOL pifCollectSignal_Start()
{
	PifCollectSignal *p_cs = &s_collect_signal;
	PifCollectSignalChannel *p_channel;
	uint16_t index = 0;
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	char text[PIF_COLLECT_SIGNAL_TEXT_SIZE + CS_LINE_SIZE];
	uint8_t stage;
#endif

	if (p_cs->step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
#ifdef PIF_COLLECT_SIGNAL_NO_VCD
	// The backend is the only output there is.
	if (!p_cs->p_backend) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}
#else
	#if PIF_CORE_COUNT > 1 && PIF_COLLECT_SIGNAL_CORE != PIF_LOG_CORE
	// Without a backend the dump leaves through pifLog, and the transfer task then disables the log for
	// the length of it and reads its drop count to know whether a pass got through. Both belong to the
	// core that owns the log (7.2), so this combination is refused rather than left to go wrong where
	// nothing would report it. Attach a backend, or put the two on the same core.
	if (!p_cs->p_backend) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}
	#endif
#endif

	for (p_channel = p_cs->p_head; p_channel; p_channel = p_channel->__p_next) {
		p_channel->__state = CS_CH_CAPTURE;
		p_channel->__index = index++;
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
		p_channel->__start_value = p_channel->_value;
#endif
	}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	pif_GetDateTime(&p_cs->start_datetime, NULL);
	for (uint8_t core = 0; core < PIF_CORE_COUNT; core++) p_cs->drop_count[core] = 0;
	p_cs->base_time = 0;
	p_cs->last_time = 0;
#endif

	if (p_cs->p_backend) {
		// Running before the backend is told, so the channels it looks at are in the capture and a
		// change put from an interrupt meanwhile reaches it.
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
		p_cs->start_time = _getTime();
#endif
		p_cs->step = CS_STEP_COLLECT;
		if (!(*p_cs->p_backend->evt_start)(p_cs->p_backend_context)) {
			p_cs->step = CS_STEP_IDLE;
			return FALSE;
		}
		return TRUE;
	}

#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	if (p_cs->method == CSM_LOG) {
		pifLog_Disable();

		stage = CS_HS_DATE;
		p_channel = p_cs->p_head;
		while (stage < CS_HS_DONE) {
			if (_formatHeader(text, sizeof(text), &stage, &p_channel)) pifLog_Print(LT_VCD, text);
		}
	}
	else {
		for (uint8_t core = 0; core < PIF_CORE_COUNT; core++) pifRingBuffer_Empty(&p_cs->buffer[core]);
	}

	p_cs->start_time = _getTime();
	p_cs->step = CS_STEP_COLLECT;
#endif
	return TRUE;
}

void pifCollectSignal_Stop()
{
	PifCollectSignal *p_cs = &s_collect_signal;
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	char text[CS_LINE_SIZE];
#endif

	if (p_cs->step != CS_STEP_COLLECT) return;

	if (p_cs->p_backend) {
		(*p_cs->p_backend->evt_stop)(p_cs->p_backend_context);
	}
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	else if (p_cs->method == CSM_LOG) {
		if (_formatTime(text, _getTime() - p_cs->start_time, &p_cs->last_time)) pifLog_Print(LT_VCD, text);
		pifLog_Enable();
	}
	else {
		_putRecord(CS_INDEX_END, 0);
	}
#endif
	p_cs->step = CS_STEP_IDLE;
}

BOOL pifCollectSignal_IsCollecting()
{
	return s_collect_signal.step == CS_STEP_COLLECT;
}

void pifCollectSignal_Put(PifCollectSignalChannel *p_channel, uint32_t value)
{
	PifCollectSignal *p_cs = &s_collect_signal;
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	char text[CS_LINE_SIZE];
	int len;
#endif

	value = _maskValue(p_channel, value);
	if (value == p_channel->_value) return;
	p_channel->_value = value;

	if (p_cs->step != CS_STEP_COLLECT || p_channel->__state != CS_CH_CAPTURE) return;

	if (p_cs->p_backend) {
		(*p_cs->p_backend->evt_change)(p_cs->p_backend_context, p_channel, value);
	}
#ifndef PIF_COLLECT_SIGNAL_NO_VCD
	else if (p_cs->method == CSM_LOG) {
		len = _formatTime(text, _getTime() - p_cs->start_time, &p_cs->last_time);
		_formatValue(text + len, p_channel, value);
		pifLog_Print(LT_VCD, text);
	}
	else {
		_putRecord(p_channel->__index, value);
	}
#endif
}

void pifCollectSignal_PutReal(PifCollectSignalChannel *p_channel, float value)
{
	uint32_t raw;

	memcpy(&raw, &value, sizeof(raw));
	pifCollectSignal_Put(p_channel, raw);
}

#ifdef PIF_USE_TAG

void pifCollectSignal_SetTagSet(PifCollectSignalChannel *p_channel, const struct StPifTagSet *p_set)
{
	p_channel->_p_tag_set = p_set;
}

void pifCollectSignal_PutTagged(PifCollectSignalChannel *p_channel, uint32_t value, const uint32_t *p_tags,
		uint8_t count)
{
	PifCollectSignal *p_cs = &s_collect_signal;

	if (!p_cs->p_backend || !p_cs->p_backend->evt_change_tagged || !p_channel->_p_tag_set) {
		pifCollectSignal_Put(p_channel, value);			// the VCD output and a backend without tags: the value only
		return;
	}
	value = _maskValue(p_channel, value);
	if (value == p_channel->_value) return;
	p_channel->_value = value;

	if (p_cs->step != CS_STEP_COLLECT || p_channel->__state != CS_CH_CAPTURE) return;
	(*p_cs->p_backend->evt_change_tagged)(p_cs->p_backend_context, p_channel, value, p_tags, count);
}

#endif	// PIF_USE_TAG

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

BOOL pifCollectSignal_PrintLog()
{
	PifCollectSignal *p_cs = &s_collect_signal;

	// A capture that went to a backend left nothing here.
	if (p_cs->method != CSM_BUFFER || p_cs->p_backend) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	if (p_cs->step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	p_cs->stage = CS_HS_DATE;
	p_cs->p_cursor = p_cs->p_head;
	p_cs->last_time = p_cs->base_time;
	p_cs->retry = FALSE;
	p_cs->step = CS_STEP_PRINT;

	pifLog_Disable();
	pifTask_Resume(p_cs->p_task);
	return TRUE;
}

BOOL pifCollectSignal_IsPrinting()
{
	return s_collect_signal.step == CS_STEP_PRINT;
}

uint32_t pifCollectSignal_GetDropCount()
{
	return _dropTotal();
}

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

BOOL pifCollectSignal_AttachBackend(const PifCollectSignalBackend *p_backend, PifContext *p_context)
{
	if (p_backend && (!p_backend->evt_start || !p_backend->evt_change || !p_backend->evt_stop)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (s_collect_signal.step != CS_STEP_IDLE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	s_collect_signal.p_backend = p_backend;
	s_collect_signal.p_backend_context = p_backend ? p_context : NULL;
	return TRUE;
}

const PifCollectSignalChannel *pifCollectSignal_GetFirstChannel()
{
	return s_collect_signal.p_head;
}

const PifCollectSignalChannel *pifCollectSignal_GetNextChannel(const PifCollectSignalChannel *p_channel)
{
	return p_channel ? p_channel->__p_next : NULL;
}

BOOL pifCollectSignal_IsCapturing(const PifCollectSignalChannel *p_channel)
{
	return p_channel && s_collect_signal.step == CS_STEP_COLLECT && p_channel->__state == CS_CH_CAPTURE;
}

uint16_t pifCollectSignal_GetIndex(const PifCollectSignalChannel *p_channel)
{
	return p_channel->__index;
}

#endif	// PIF_COLLECT_SIGNAL
