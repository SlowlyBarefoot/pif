// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_collect_signal.h
 * @brief Records value changes of signals as a VCD file for a waveform viewer.
 *
 * Records value changes of channels as a VCD (Value Change Dump) file, which a waveform viewer
 * such as GTKWave shows directly.
 *
 * A channel is a PifCollectSignalChannel the caller owns, usually a member of the object whose
 * signal it records, so no memory is allocated per channel. Any code can add one:
 *
 *     static PifCollectSignalChannel s_level;
 *
 *     pifCollectSignal_AddChannel(&s_level, "level", PIF_ID_AUTO, CSVT_REG, 12, 0);
 *     pifCollectSignal_Start();
 *     ...
 *     pifCollectSignal_Put(&s_level, adc_value);
 *
 * pifCollectSignal_Put() may be called whether or not the channel is added or a capture is
 * running. It always keeps the last value, so the value at pifCollectSignal_Start() becomes the
 * initial value of the dump, and it records only a change made during a capture.
 *
 * CSM_LOG prints each change through pifLog at once. CSM_BUFFER, chosen by InitHeap/InitStatic,
 * stores each change as a 10 byte record and prints the dump later with
 * pifCollectSignal_PrintLog(), so a capture costs no formatting and no UART time. What a capture
 * that fills the buffer keeps is chosen with pifCollectSignal_ChangeOverflow(), and the dump says
 * how many changes were dropped.
 *
 * A backend, such as a recorder, can take the changes instead of the VCD output. Attached with
 * pifCollectSignal_AttachBackend(), it is told when a capture starts and stops, and gets every change
 * recorded during it. It finds the channels with pifCollectSignal_GetFirstChannel() and
 * pifCollectSignal_GetNextChannel().
 *
 * The signals of PIF modules are added with the SetCsFlag of each module. An application can list them instead
 * in a table of PifCollectSignalSource and give it to pifCollectSignal_Init(): each entry is a signal of an
 * object with the name the dump shows, and whether Init adds it. pifCollectSignal_EnableSource() adds or removes
 * one later, and the name stays with its channel, whatever order the channels come in:
 *
 *     static BOOL _gate(const PifCollectSignalSource *p_source, BOOL enable)
 *     {
 *         if (enable) return pifSolenoid_SetCsFlag(p_source->p_object, p_source->index, p_source->flag);
 *         pifSolenoid_ResetCsFlag(p_source->p_object, p_source->index, p_source->flag);
 *         return TRUE;
 *     }
 *
 *     static const PifCollectSignalSource c_source[] = {
 *         { _gate, &g_gate, "Gate1Act", SN_CSF_ACTION_BIT, 0, TRUE },
 *         { _gate, &g_gate, "Gate2Act", SN_CSF_ACTION_BIT, 1, FALSE }
 *     };
 *
 *     pifCollectSignal_Init("top", c_source, 2);
 *
 * PIF_COLLECT_SIGNAL_NO_VCD leaves the VCD output out, CSM_LOG and CSM_BUFFER with their functions, for an
 * application whose captures all go to a backend. pifCollectSignal_Start() then needs a backend.
 */
#ifndef PIF_COLLECT_SIGNAL_H
#define PIF_COLLECT_SIGNAL_H


#include "core/pif.h"
#ifdef PIF_USE_TAG
	// The tag sets are of pif-pro (monitor/pif_tag.h), whose backends write them: here a channel only holds one
	// and passes the values on, so the type need not be known.
	struct StPifTagSet;
#endif


#ifdef PIF_COLLECT_SIGNAL

/// Characters of text a transfer task pass hands to pifLog at most, beyond the line it is on.
#ifndef PIF_COLLECT_SIGNAL_TEXT_SIZE
#define PIF_COLLECT_SIGNAL_TEXT_SIZE	96
#endif

#if PIF_CORE_COUNT > 1
/// The core that drains the per-core buffers and writes the dump out (docs/specs/pif-multicore.md 7.1).
/// The counterpart of PIF_LOG_CORE: any core may call pifCollectSignal_Put(), and each puts its changes in
/// a buffer of its own, while this one takes them out. Which core it is belongs to the board, the same way
/// the log's does (2.2), and every image has to name the same one.
///
/// pifCollectSignal_InitHeap() and pifCollectSignal_InitStatic() make the transfer task, so they are this
/// core's to call: from anywhere else they fail with E_WRONG_CORE rather than leave the consumer where it
/// does not belong. pifCollectSignal_Init(), which makes no task, is not restricted.
///
/// It is free of PIF_LOG_CORE only when a backend takes the captures. Without one the dump leaves through
/// pifLog, and the transfer task then holds the log back and reads its drop count, which belong to the log
/// core: there the two have to be the same, and pifCollectSignal_Start() refuses when they are not.
#ifndef PIF_COLLECT_SIGNAL_CORE
	#define PIF_COLLECT_SIGNAL_CORE			0
#endif
#endif

/// index of the SetCsFlag/ResetCsFlag of the modules for every device of the instance
#define PIF_CS_INDEX_ALL				0xFF

/// Bytes a channel keeps for its name, the terminating NUL included.
#ifndef PIF_COLLECT_SIGNAL_NAME_SIZE
#define PIF_COLLECT_SIGNAL_NAME_SIZE	8
#endif


/**
 * @brief Time unit of the timestamps in the dump.
 */
typedef enum EnPifCollectSignalScale
{
	CSS_1S				= 0,	///< Seconds
	CSS_1MS				= 1,	///< Default
	CSS_1US				= 2		///< Microseconds
} PifCollectSignalScale;

/**
 * @brief Where the changes go during a capture.
 */
typedef enum EnPifCollectSignalMethod
{
	CSM_LOG				= 0,	///< Printed through pifLog at once
	CSM_BUFFER			= 1		///< Stored in a buffer and printed later with pifCollectSignal_PrintLog()
} PifCollectSignalMethod;

/// What CSM_BUFFER keeps when a capture fills the buffer. The end time of the capture is kept
/// either way.
typedef enum EnPifCollectSignalOverflow
{
	/// Default. The changes from the start, until the buffer is full. Fits a capture started
	/// right before the event of interest.
	CSO_KEEP_FIRST		= 0,
	/// The latest changes, which push the oldest out. The dump then begins at the time of the last
	/// change pushed out, with the values of that time. Fits a capture stopped right after the
	/// event of interest.
	CSO_KEEP_LAST		= 1
} PifCollectSignalOverflow;

/**
 * @brief VCD variable type of a channel.
 */
typedef enum EnPifCollectSignalVarType
{
	CSVT_INTEGER		= 0,	///< integer
	CSVT_REAL			= 1,	///< Put with pifCollectSignal_PutReal(). The width is ignored.
	CSVT_REG			= 2,	///< reg, a value of the given width in bits
	CSVT_WIRE			= 3		///< wire, a value of the given width in bits
} PifCollectSignalVarType;

/**
 * @struct StPifCollectSignalChannel
 * @brief One signal of the dump. The caller owns it and zero initializes it, or leaves that to
 *        static storage, before its first use.
 */
typedef struct StPifCollectSignalChannel
{
	// Read-only Member Variable
	char _name[PIF_COLLECT_SIGNAL_NAME_SIZE];	///< Name of the signal in the dump
	uint32_t _value;							///< Last value, raw bits of a float for CSVT_REAL
	PifId _id;									///< ID of the object, added to the name
	uint8_t _var_type;							///< PifCollectSignalVarType
	uint8_t _width;								///< Width in bits

	// Private Member Variable
	uint8_t __state;
	uint8_t __source;				///< Its PifCollectSignalSource, numbered from 1, or 0 for none
	uint16_t __index;
	uint32_t __start_value;
	struct StPifCollectSignalChannel *__p_next;
#ifdef PIF_USE_TAG
	const struct StPifTagSet *_p_tag_set;	///< Tags its changes may carry (pifCollectSignal_SetTagSet()), NULL for none
#endif
} PifCollectSignalChannel;

typedef struct StPifCollectSignalSource PifCollectSignalSource;

/**
 * @brief Adds the signal of a source, usually with the SetCsFlag of its module, or removes it with ResetCsFlag.
 * @param p_source The source.
 * @param enable TRUE to add the signal, FALSE to remove it.
 * @return TRUE on success, otherwise FALSE.
 */
typedef BOOL (*PifActCollectSignalSource)(const PifCollectSignalSource *p_source, BOOL enable);

/**
 * @struct StPifCollectSignalSource
 * @brief A signal of an object and the name the dump shows for it, an entry of the table of
 *        pifCollectSignal_Init(). The table is usually const and must stay valid while the collector is used.
 */
struct StPifCollectSignalSource
{
	PifActCollectSignalSource act_enable;	///< Adds or removes the signal
	void *p_object;			///< Object of the signal, for act_enable
	const char *p_name;		///< Name of the signal in the dump, without spaces
	uint16_t flag;			///< Signal of the object, a _BIT value of its module: one, so that one channel gets the name
	uint8_t index;			///< index of the SetCsFlag of the module: the device of an object that has several
	BOOL enable;			///< Added by pifCollectSignal_Init()
};

/**
 * @struct StPifCollectSignalBackend
 * @brief Takes the changes of a capture in place of the VCD output.
 */
typedef struct StPifCollectSignalBackend
{
	/// Called by pifCollectSignal_Start() once the channels of the capture are fixed. Returning FALSE
	/// refuses the start.
	BOOL (*evt_start)(PifContext *p_context);
	/// A change of a channel of the capture. Called from where pifCollectSignal_Put() is, which may be
	/// an interrupt.
	void (*evt_change)(PifContext *p_context, const PifCollectSignalChannel *p_channel, uint32_t value);
	/// Called by pifCollectSignal_Stop().
	void (*evt_stop)(PifContext *p_context);
	/// A change with tags (pifCollectSignal_PutTagged(), PIF_USE_TAG). NULL: the value goes to evt_change and the
	/// tags are dropped. Called from where pifCollectSignal_PutTagged() is, which may be an interrupt.
	void (*evt_change_tagged)(PifContext *p_context, const PifCollectSignalChannel *p_channel, uint32_t value,
			const uint32_t *p_tags, uint8_t count);
} PifCollectSignalBackend;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes the collector for CSM_LOG, which prints each change at once.
 * @param p_module_name Scope name of the dump. It must stay valid while the collector is used.
 * @param p_source Signals to add by name, those with enable in the order of the table, or NULL for none. The
 *        objects of the table must be initialized already.
 * @param count Entries of p_source, up to 255.
 * @return TRUE on success. FALSE when a source could not be added: the others are added all the same.
 */
BOOL pifCollectSignal_Init(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count);

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Initializes the collector for CSM_BUFFER with a buffer allocated from the heap.
 * @param p_module_name Scope name of the dump. It must stay valid while the collector is used.
 * @param p_source Signals to add by name, or NULL for none. See pifCollectSignal_Init().
 * @param count Entries of p_source.
 * @param size Buffer size in bytes, split evenly among the cores (7.1). Each change takes 10 bytes, and every core's share needs 21 of them at the least.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_InitHeap(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count,
		uint16_t size);

/**
 * @brief Initializes the collector for CSM_BUFFER with a buffer the caller provides.
 * @param p_module_name Scope name of the dump. It must stay valid while the collector is used.
 * @param p_source Signals to add by name, or NULL for none. See pifCollectSignal_Init().
 * @param count Entries of p_source.
 * @param size Buffer size in bytes, split evenly among the cores (7.1). Each change takes 10 bytes, and every core's share needs 21 of them at the least.
 * @param p_buffer Buffer of size bytes.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_InitStatic(const char *p_module_name, const PifCollectSignalSource *p_source, uint8_t count,
		uint16_t size, uint8_t *p_buffer);

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Removes every channel, stops a capture or a transfer and releases the buffer. The sources of
 *        pifCollectSignal_Init() are forgotten.
 */
void pifCollectSignal_Clear();

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Gets the period of the transfer task of CSM_BUFFER.
 * @return Period in microseconds.
 */
uint32_t pifCollectSignal_GetTransferPeriod();

/**
 * @brief Sets the period of the transfer task of CSM_BUFFER.
 * @param period1ms Period in milliseconds. It must not be 0.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_SetTransferPeriod(uint16_t period1ms);

/**
 * @brief Changes the time unit of the dump. Not allowed during a capture or a transfer.
 * @param scale Time unit.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_ChangeScale(PifCollectSignalScale scale);

/**
 * @brief Changes how changes are output. Not allowed during a capture or a transfer, and
 *        CSM_BUFFER needs the buffer of InitHeap/InitStatic.
 * @param method Output method.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_ChangeMethod(PifCollectSignalMethod method);

/**
 * @brief Chooses what CSM_BUFFER keeps when a capture fills the buffer. Not allowed during a
 *        capture or a transfer.
 * @param overflow CSO_KEEP_FIRST (default) or CSO_KEEP_LAST.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_ChangeOverflow(PifCollectSignalOverflow overflow);

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Adds a channel to the dump. A channel added during a capture joins the next one, and
 *        adding a channel that is already added changes nothing but the source of
 *        pifCollectSignal_EnableSource() it is added for, which names it.
 * @param p_channel Channel the caller owns.
 * @param p_name Signal name without spaces, shorter than PIF_COLLECT_SIGNAL_NAME_SIZE. It is copied
 *        into the channel, so it may be built in a temporary buffer. A longer name is refused rather
 *        than cut, which could make two channels look alike.
 * @param id Appended to the name as "_<hex>" to tell instances apart, or PIF_ID_AUTO for none.
 * @param var_type VCD variable type.
 * @param width Bits of the value, 1 to 32. Ignored for CSVT_REAL.
 * @param initial_value Value until the first pifCollectSignal_Put().
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_AddChannel(PifCollectSignalChannel *p_channel, const char *p_name, PifId id,
		PifCollectSignalVarType var_type, uint8_t width, uint32_t initial_value);

/**
 * @brief Removes a channel. Allowed at any time, and a channel that is not added is ignored.
 * @param p_channel Channel to remove.
 */
void pifCollectSignal_RemoveChannel(PifCollectSignalChannel *p_channel);

/**
 * @brief Adds or removes the signal of a source of pifCollectSignal_Init(), with its name. Allowed at any time,
 *        as pifCollectSignal_AddChannel() and pifCollectSignal_RemoveChannel() are. A signal added again comes
 *        after the channels there are.
 * @param index Entry of the table of pifCollectSignal_Init().
 * @param enable TRUE to add, FALSE to remove.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_EnableSource(uint8_t index, BOOL enable);

/**
 * @brief Tells whether the signal of a source of pifCollectSignal_Init() is added.
 * @param index Entry of the table of pifCollectSignal_Init().
 * @return TRUE when a channel of it is added.
 */
BOOL pifCollectSignal_IsSourceEnabled(uint8_t index);

/**
 * @brief Gets the source a channel was added for, whose p_name names it in the dump.
 * @param p_channel A channel.
 * @return The entry of the table of pifCollectSignal_Init(), or NULL for a channel added otherwise.
 */
const PifCollectSignalSource *pifCollectSignal_GetSource(const PifCollectSignalChannel *p_channel);

/**
 * @brief Starts a capture of the channels added so far, from time 0. A capture that was not
 *        printed yet is discarded. The channels are numbered from 0 in the order they were added,
 *        see pifCollectSignal_GetIndex().
 * @return TRUE on success, otherwise FALSE (E_CANNOT_USE without a backend under PIF_COLLECT_SIGNAL_NO_VCD).
 */
BOOL pifCollectSignal_Start();

/**
 * @brief Stops the capture and records its end time.
 */
void pifCollectSignal_Stop();

/**
 * @brief Tells whether a capture is running, from pifCollectSignal_Start() until
 *        pifCollectSignal_Stop().
 * @return TRUE while capturing.
 */
BOOL pifCollectSignal_IsCollecting();

/**
 * @brief Sets the value of a channel and records it if it changed during a capture.
 * @param p_channel Target channel.
 * @param value New value. Bits above the width are ignored.
 */
void pifCollectSignal_Put(PifCollectSignalChannel *p_channel, uint32_t value);

/**
 * @brief Sets the value of a CSVT_REAL channel and records it if it changed during a capture.
 * @param p_channel Target channel.
 * @param value New value.
 */
void pifCollectSignal_PutReal(PifCollectSignalChannel *p_channel, float value);

#ifdef PIF_USE_TAG

/**
 * @fn pifCollectSignal_SetTagSet
 * @brief Sets the tags the changes of the channel may carry. Set it before a capture starts: the set goes out
 *        with the list of channels.
 * @param p_set A set kept in flash, or NULL for none (the default).
 */
void pifCollectSignal_SetTagSet(PifCollectSignalChannel *p_channel, const struct StPifTagSet *p_set);

/**
 * @fn pifCollectSignal_PutTagged
 * @brief A change of the channel with its tags. As pifCollectSignal_Put(), nothing is recorded when the value is
 *        the same as before: tags go with a change. The VCD output keeps the value only. May be called from an
 *        interrupt.
 * @param p_tags Values in the order of the set of the channel, as uint32_t (an int32_t cast, the bits of a float).
 * @param count Tags given; those after it are unknown.
 */
void pifCollectSignal_PutTagged(PifCollectSignalChannel *p_channel, uint32_t value, const uint32_t *p_tags,
		uint8_t count);

#endif	// PIF_USE_TAG

#ifndef PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Prints the stopped capture of CSM_BUFFER through pifLog from the transfer task.
 *        Other log output is held back until it is done.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_PrintLog();

/**
 * @brief Tells whether pifCollectSignal_PrintLog() is still transferring.
 * @return TRUE while transferring.
 */
BOOL pifCollectSignal_IsPrinting();

/**
 * @brief Gets how many changes of the last capture did not fit in the buffer.
 * @return Dropped changes.
 */
uint32_t pifCollectSignal_GetDropCount();

#endif	// PIF_COLLECT_SIGNAL_NO_VCD

/**
 * @brief Sends the captures to a backend instead of the VCD output, or back to it. Not allowed during
 *        a capture or a transfer. pifCollectSignal_Init() and pifCollectSignal_Clear() detach it.
 * @param p_backend Backend that stays valid while it is attached, or NULL to detach it.
 * @param p_context Passed to the functions of the backend.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCollectSignal_AttachBackend(const PifCollectSignalBackend *p_backend, PifContext *p_context);

/**
 * @brief Gets the first channel added, to walk them all with pifCollectSignal_GetNextChannel().
 * @return First channel in the order they were added, or NULL when there is none.
 */
const PifCollectSignalChannel *pifCollectSignal_GetFirstChannel();

/**
 * @brief Gets the channel added after the given one.
 * @param p_channel A channel that is added.
 * @return Next channel, or NULL after the last.
 */
const PifCollectSignalChannel *pifCollectSignal_GetNextChannel(const PifCollectSignalChannel *p_channel);

/**
 * @brief Tells whether a channel is in the running capture, that is, was added before it started.
 * @param p_channel Channel to check.
 * @return TRUE when its changes are recorded now.
 */
BOOL pifCollectSignal_IsCapturing(const PifCollectSignalChannel *p_channel);

/**
 * @brief Gets the number pifCollectSignal_Start() gave a channel: 0 for the first channel added, then
 *        one more for each. A backend can use it as a compact channel ID.
 * @param p_channel A channel that is in the running capture.
 * @return Number of the channel in the capture.
 */
uint16_t pifCollectSignal_GetIndex(const PifCollectSignalChannel *p_channel);

#ifdef __cplusplus
}
#endif

#endif	// PIF_COLLECT_SIGNAL


#endif	// PIF_COLLECT_SIGNAL_H
