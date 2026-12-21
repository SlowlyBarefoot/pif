// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_log.h
 * @brief Log output over a UART, with an optional command line.
 *
 * The log has three tiers. pifLog_Printf() and the other print functions are the input: they format a line
 * with a time stamp and the log type. The outputs are the UART given to pifLog_AttachUart() and every
 * PifLogSink added with pifLog_AddSink(). Between them sits the log buffer, when the log is started with
 * pifLog_InitHeap() or pifLog_InitStatic():
 *
 * - Without it (pifLog_Init()), a print hands the line to every output at once.
 * - With it, a print only stores the line, and the task of the log hands it to the outputs. Each output
 *   reads the buffer at its own pace. When the buffer is full the oldest lines give way, and an output that
 *   had not read them yet counts them in its drop_count. An output added later gets what the buffer still
 *   holds, so lines printed before the UART was attached still reach it.
 *
 * With pifLog_UseCommand() the UART also takes commands from a table of PifLogCmdEntry, with the built-in
 * commands for the version, the status, the log flags and the outputs (pifLog_CmdLog()). The command line
 * itself, its echo and prompt, and what a command prints with LT_NONE go to the UART at once, so they keep
 * their order whatever is waiting in the buffer. When the output of a command is longer than the transmit
 * buffer of pifLog_AttachUart(), the rest of it and the prompt wait in the log buffer and go out in order.
 *
 * A command whose output is longer than the log buffer hands it over with pifLog_SetEmitter() instead of
 * printing all of it in one go: the task of the log then asks it for the next piece whenever the transmit
 * buffer has room, so the output waits on the UART rather than on a buffer large enough to hold it whole.
 */
#ifndef PIF_LOG_H
#define PIF_LOG_H


#include "communication/pif_uart.h"


#ifndef PIF_LOG_LINE_SIZE
#define PIF_LOG_LINE_SIZE			80	///< Longest line pifLog_Printf() formats, in bytes
#endif

#define PIF_LOG_CMD_MAX_ARGS        8	///< Most arguments of a command, the command name included

/** @name Command results
 *  Values a command processor returns. A command may return PIF_LOG_CMD_USER_ERROR or lower for errors
 *  of its own.
 *  @{
 */
#define PIF_LOG_CMD_NO_ERROR        (0)		///< Done
#define PIF_LOG_CMD_BAD_CMD         (-1)	///< No such command
#define PIF_LOG_CMD_TOO_MANY_ARGS   (-2)	///< More than PIF_LOG_CMD_MAX_ARGS arguments
#define PIF_LOG_CMD_TOO_FEW_ARGS   	(-3)	///< Not enough arguments
#define PIF_LOG_CMD_INVALID_ARG		(-4)	///< An argument is not valid
#define PIF_LOG_CMD_USER_ERROR		(-10)	///< User defined error
/** @} */

/** @name Messages of dropped packets
 *  Wording shared by the protocol modules when they log a packet they drop. Pasted into the format
 *  string, so an unused one costs nothing and the same one used by several modules is stored once.
 *  @{
 */
#define PIF_LOG_MSG_WRONG_CRC			"Wrong CRC"			///< "Wrong CRC"
#define PIF_LOG_MSG_BAD_FRAME			"Bad Frame"			///< "Bad Frame"
#define PIF_LOG_MSG_UNKNOWN_FUNCTION	"Unknown Function"	///< "Unknown Function"
#define PIF_LOG_MSG_INVALID_RESPONSE	"Invalid Response"	///< "Invalid Response"
#define PIF_LOG_MSG_INVALID_PACKET_NO	"Invalid Packet No"	///< "Invalid Packet No"
#define PIF_LOG_MSG_OUT_OF_SEQUENCE		"Out of Sequence"	///< "Out of Sequence"
/** @} */


/**
 * @brief Type of a log line. INFO, WARN, ERROR and COMM lines get a time stamp and a type letter.
 */
typedef enum EnPifLogType
{
	LT_NONE		= 0,	///< Plain text without a prefix
	LT_VCD		= 1,	///< Collect Signal : VCD file
	LT_INFO		= 2,	///< Information
	LT_WARN		= 3,	///< Warning
	LT_ERROR	= 4,	///< Error
	LT_COMM		= 5		///< Communication trace
} PifLogType;

#define PIF_LOG_TYPE_MASK(TYPE)		(1U << (TYPE))	///< Bit of a PifLogType in PifLogSink.type_mask
#define PIF_LOG_TYPE_ALL			0x3FU			///< Every PifLogType

typedef struct StPifLogSink PifLogSink;

/**
 * @brief Takes one piece of the log. It must not wait: return FALSE when there is no room, which drops it.
 * @param p_sink The sink.
 * @param type Type of the line.
 * @param p_prefix What the UART gets before the text: the time line once a minute
 *                 ("\nSS.mmm T YY/MM/DD hh:mm ", the year counted from 2000) and "\nSS.mmm X " for
 *                 LT_INFO to LT_COMM. NULL for the other types and for pifLog_PrintChar().
 * @param p_text The text without the prefix.
 */
typedef BOOL (*PifActLogSinkWrite)(PifLogSink *p_sink, PifLogType type, const char *p_prefix, const char *p_text);

/**
 * @brief Tells how many bytes a readable sink holds.
 */
typedef uint32_t (*PifActLogSinkSize)(PifLogSink *p_sink);

/**
 * @brief Reads what a readable sink holds, as the text it was given: prefixes and texts one after another.
 *        It is called from the task of the log, so it may take as long as the medium needs.
 * @param offset Offset from the start of what it holds.
 * @return Bytes read, 0 at the end.
 */
typedef uint16_t (*PifActLogSinkRead)(PifLogSink *p_sink, uint32_t offset, uint8_t *p_buffer, uint16_t size);

/**
 * @struct StPifLogSink
 * @brief An output of the log. Embed it as the first member of a sink object and add it with
 *        pifLog_AddSink(). Sinks get lines whether the log is enabled or not.
 *
 * Without the log buffer act_write is called from the print function, and a refused piece is lost. With
 * the buffer it is called from the task of the log, and a refused piece is offered again later: it is
 * only lost when the buffer has to give it way first.
 *
 * A sink that can read back what it stored, such as a file on an SD card, sets act_size and act_read and
 * a p_name, so the log command can show it on the terminal.
 */
struct StPifLogSink
{
	PifActLogSinkWrite act_write;	///< Writer of the sink
	uint8_t type_mask;				///< PIF_LOG_TYPE_MASK() of the types it gets
	uint32_t drop_count;			///< Pieces lost: refused without the buffer, pushed out of it with it
	const char *p_name;				///< Name in the log command, or NULL
	PifActLogSinkSize act_size;		///< Size of what it holds, or NULL when it cannot be read back
	PifActLogSinkRead act_read;		///< Reader of what it holds, or NULL when it cannot be read back

	// Private
	PifLogSink *__p_next;
	uint32_t __read_pos;			///< Next piece of the log buffer it gets
	uint32_t __lost;				///< Lines pushed out at __read_pos, told of before the next piece it gets
};

/**
 * @brief Gets a control character the command line does not handle itself.
 */
typedef void (*PifEvtLogControlChar)(char ch);

/**
 * @brief Sends the next piece of an output handed over with pifLog_SetEmitter(). The task of the log calls
 *        it whenever the transmit buffer of the UART has room, so what it prints with LT_NONE goes straight
 *        to the terminal and no part of the output has to wait in the log buffer.
 *
 * It prints with pifLog_Print() and pifLog_Printf() as the command itself would, and returns as soon as it
 * has written what fits in room: the next piece is a call of its own. Writing more than room is allowed but
 * not free -- the rest waits in the log buffer as the output of an ordinary command does, and the next call
 * comes only once the UART has caught up with it.
 *
 * @param p_context The object given to pifLog_SetEmitter().
 * @param room Bytes the transmit buffer has free: at least PIF_LOG_LINE_SIZE, or all of a transmit buffer
 *             smaller than that.
 * @return TRUE while there is more to send, FALSE when the output is done. It is not called again after
 *         FALSE, nor after a key on the terminal has stopped the output.
 */
typedef BOOL (*PifActLogEmit)(PifContext *p_context, uint16_t room);

/**
 * @class StPifLogCmdEntry
 * @brief One command of the command line, in the table given to pifLog_UseCommand().
 *
 * A command is done by processor. It gets its entry, so one function serves several objects, each under its own name
 * with its own p_context, and needs no global to find its object. p_context comes last, so a table that gives only the
 * first four still builds:
 *
 *     { "help", pifLog_CmdHelp, "This command", NULL },
 *     { "trace", pifTrace_CmdTrace, "Trace", "start | stop | status", &s_trace },
 *     { "rec", pifRecorder_CmdRec, "Recorder", "start | stop | status | mark <text>", &g_recorder },
 */
struct StPifLogCmdEntry;

typedef struct StPifLogCmdEntry
{
    //! A pointer to a string containing the name of the command.
    const char* p_name;

    //! A function pointer to the implementation of the command. It gets its entry as p_entry.
    int (*processor)(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

    //! A pointer to a string of brief help text for the command.
    const char* p_help;

    //! A pointer to a string of brief help text for the arguments.
    const char* p_args;

    //! The object the command acts on.
    PifContext *p_context;
} PifLogCmdEntry;

/**
 * @struct StPifLogFlag
 * @brief Switches of the periodic and debug logs. Each can be changed from the command line.
 */
typedef union StPifLogFlag
{
	uint32_t all;	///< All switches as one word
	struct {
		uint8_t performance			: 1;	///< Load and loop time of the main loop, every second
		uint8_t task				: 1;	///< Task statistics
		uint8_t collect_signal		: 1;	///< Collect signal messages
		uint8_t duty_motor			: 1;	///< Duty changes of the duty motors
		uint8_t step_motor			: 1;	///< State changes of the step motors
	} bt;	///< Switches one by one
} PifLogFlag;


extern PifLogFlag pif_log_flag;	///< Log switches, all OFF at start


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Starts the log without the log buffer: a print hands the line to every output at once. With
 *        PIF_LOG_COMMAND it also adds the task of the log, for the command line.
 * @return TRUE on success, FALSE when the task could not be added.
 */
BOOL pifLog_Init();

/**
 * @brief Starts the log with a log buffer from the heap, and the task that hands its lines to the outputs.
 * @param size Size of the log buffer in bytes.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifLog_InitHeap(uint16_t size);

/**
 * @brief Starts the log with a log buffer of the caller's, and the task that hands its lines to the
 *        outputs.
 * @param size Size of p_buffer in bytes.
 * @param p_buffer Buffer of size bytes. It must stay valid while the log is used.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifLog_InitStatic(uint16_t size, uint8_t* p_buffer);

/**
 * @brief Stops the log: detaches the UART, removes the sinks and frees the buffers and the task.
 */
void pifLog_Clear();

#ifdef PIF_LOG_COMMAND

/**
 * @brief Turns on the command line on the UART of the log. Only with PIF_LOG_COMMAND.
 * @param size Size of the line buffer, the longest command line plus 3. At least 4.
 * @param p_cmd_table Commands, ending with an entry whose p_name is NULL. The table must
 *                    stay valid.
 * @param p_prompt Prompt shown before each command line. It must stay valid.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifLog_UseCommand(uint8_t size, const PifLogCmdEntry* p_cmd_table, const char* p_prompt);

/**
 * @brief Sets the callback that gets the control characters the command line does not handle itself.
 * @param evt_control_char Callback, or NULL.
 */
void pifLog_AttachEvent(PifEvtLogControlChar evt_control_char);

/**
 * @brief Turns the echo of the typed characters on or off. It starts on. Turn it off for a terminal that shows
 *        what is typed itself, as most RTT viewers do. The new line, erasing, completion and the redrawn line
 *        still go out, since such a terminal does not do them.
 * @param echo TRUE to echo the typed characters, FALSE not to.
 */
void pifLog_SetEcho(BOOL echo);

/**
 * @brief Hands the rest of an output over to the task of the log, which asks act_emit for it piece by piece
 *        as the transmit buffer of the UART makes room. A command processor calls it just before it returns,
 *        instead of printing an output the log buffer would then have to hold whole, and the prompt waits
 *        until the last piece has gone out. Only with PIF_LOG_COMMAND.
 *
 * The terminal takes one output at a time: this is refused while "log show", "log cat" or another emitter
 * has it. A key on the terminal ends it, as it ends a dump, and act_emit is simply not called again -- so
 * what it reads has to stay valid without it being told, which a table of parameters or of commands does.
 *
 * While it runs, the lines of the log itself wait in the log buffer as they do during a dump, so that the
 * output comes out in one piece.
 *
 * @param act_emit Sends the next piece. It must not be NULL.
 * @param p_context The object it acts on, or NULL.
 * @return TRUE on success, FALSE with pif_error set when the terminal is busy.
 */
BOOL pifLog_SetEmitter(PifActLogEmit act_emit, PifContext *p_context);

#endif

/**
 * @brief Lets lines go out to the UART again. The log starts enabled.
 */
void pifLog_Enable();

/**
 * @brief Stops lines going out to the UART, except collect signal (LT_VCD) lines. The lines are still
 *        stored and still go to the sinks.
 */
void pifLog_Disable();

/**
 * @brief Tells whether every output has got everything in the log buffer.
 * @return TRUE when nothing waits for an output, and always without the log buffer.
 */
BOOL pifLog_IsEmpty();

/**
 * @brief Writes one character, without a time stamp.
 *        The character is dropped when the transmit buffer is full, as a line is.
 * @param ch Single character value to output.
 */
void pifLog_PrintChar(char ch);

/**
 * @brief Returns how many lines and characters the UART lost: without the log buffer those its
 *        transmit buffer had no room for, with it those pushed out of the log buffer before the UART got
 *        them. Logging never waits for room, so this is the only place the loss is visible: a count that
 *        keeps growing means a buffer or the baud rate is too small for how much is being logged.
 * @return Number of lines and characters lost since the last reset.
 */
uint32_t pifLog_DropCount();

/**
 * @brief Clears the count reported by pifLog_DropCount().
 */
void pifLog_ResetDropCount();

/**
 * @brief The most the log buffer has ever held, in bytes, which is the size it has to be given to lose
 *        nothing. The log command shows it under "log list", so a buffer is sized by measuring rather than
 *        by guessing. It counts from the start of the log and pifLog_Clear() forgets it.
 * @return Bytes of the high-water mark, 0 without a log buffer.
 */
uint16_t pifLog_BufferPeak();

/**
 * @brief Writes a string, with a time stamp and the type letter for LT_INFO, LT_WARN, LT_ERROR and
 *        LT_COMM.
 * @param type Type of the line.
 * @param p_string Text to write.
 */
void pifLog_Print(PifLogType type, const char* p_string);

/**
 * @brief Formats and writes a line, with a time stamp and the type letter for LT_INFO, LT_WARN, LT_ERROR
 *        and LT_COMM. The format is that of pif_PrintFormat() and the line is cut at PIF_LOG_LINE_SIZE,
 *        the prefix counted in it: a line with a prefix has PIF_LOG_LINE_SIZE - 10 bytes to be written in.
 *        A conversion that does not fit in what is left of that is left out whole, not cut short, so the
 *        line comes out looking complete with one value silently missing. A line that loses a number is
 *        asking for a larger PIF_LOG_LINE_SIZE.
 * @param type Type of the line.
 * @param p_format Format string, followed by its arguments.
 */
void pifLog_Printf(PifLogType type, const char* p_format, ...);

#if PIF_CORE_COUNT > 1

/// The core that owns the log device and prints every line (docs/specs/pif-multicore.md 7.2). Every other
/// core formats its line, puts it in a ring and returns. Which core holds the UART is the board's to say,
/// not pif's, so this has no reason to be core 0 (2.2) -- but every image has to name the same one, and a
/// pifCollectSignal whose dump leaves through the log has to be consumed here too (7.1).
#ifndef PIF_LOG_CORE
	#define PIF_LOG_CORE			0
#endif

/// Bytes a core that does not own the log keeps its lines in until that core takes them out. There is no
/// back pressure, so this size is the only defence: a line that finds no room is dropped and counted by
/// pifLog_RemoteLost() (5.7 (3)(4)). It is here rather than in pif_log.c because an application that
/// reports the ring has to be able to say how large it is.
#ifndef PIF_LOG_CORE_RING_SIZE
	#define PIF_LOG_CORE_RING_SIZE	512
#endif

/**
 * @brief Lines a core lost because its ring to the log was full (docs/specs/pif-multicore.md 5.7 (3)).
 *
 * A line that found no room is dropped rather than held: making the caller wait would turn a log into a
 * channel that can stop a core. The count is what says it happened, so put it where the log is read.
 *
 * @param core Core to ask about. The core that owns the log always answers 0: its lines take no ring.
 * @return Lines lost since the start.
 */
uint32_t pifLog_RemoteLost(uint8_t core);

/**
 * @brief The most bytes a core's ring to the log has ever held (5.7 (4)).
 *
 * There is no back pressure, so the size of the ring is the only defence, and it is sized from this rather
 * than guessed. Read it after a run that logs as hard as the application ever will.
 *
 * @param core Core to ask about.
 * @return Bytes at the high water mark, or 0 for the core that owns the log.
 */
uint32_t pifLog_RemotePeak(uint8_t core);

#endif

/**
 * @brief Hands the outputs what they can take of the log buffer right now, as the task of the log does.
 *        Kept for the code written before the task did it.
 * @return TRUE while the UART still has something to get from the log buffer.
 */
BOOL pifLog_PrintInBuffer();

/**
 * @brief Sends the log through a UART, as its only client. With the command line on, the prompt is sent
 *        at once. With the log buffer, the UART gets what the buffer still holds first.
 * @param p_uart UART to send through.
 * @param size Size of the transmit buffer of the log in bytes, allocated from the heap.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifLog_AttachUart(PifUart* p_uart, uint16_t size);

/**
 * @brief Hands the log buffer to the outputs and runs the UART transmit task until everything for the
 *        UART is sent, holding the CPU. For use before a reset or a halt.
 */
void pifLog_SendAndExit();

/**
 * @brief Detaches the log from its UART and frees the transmit buffer.
 */
void pifLog_DetachUart();

/**
 * @brief Adds an output. Call it after pifLog_Init(), and not while a line may be printed from an interrupt.
 *        With the log buffer, the sink gets what the buffer still holds first. Without it (pifLog_Init()),
 *        act_write is called where the line is printed, maybe in an interrupt, so it must be short: a slow
 *        sink such as an SD card needs the log buffer.
 * @param p_sink Sink with act_write and type_mask set. It must stay valid until removed.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifLog_AddSink(PifLogSink *p_sink);

/**
 * @brief Removes an output added with pifLog_AddSink(). pifLog_Clear() removes them all.
 * @param p_sink Sink to remove.
 */
void pifLog_RemoveSink(PifLogSink *p_sink);

/**
 * @brief Built-in command that lists the commands with their help text.
 * @param argc Number of arguments.
 * @param argv Arguments.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR.
 */
int pifLog_CmdHelp(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

/**
 * @brief Built-in command for printing the version information.
 * @param argc Number of command arguments.
 * @param argv Array of command argument strings.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR.
 */
int pifLog_CmdPrintVersion(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

/**
 * @brief Built-in command for the date and time the library keeps (pif_datetime). Add it to the table as
 *        { "date", pifLog_CmdDate, "Date and time", "[<yyyy/mm/dd> [hh:mm[:ss]]]" }.
 *        - Without arguments it prints the date and the time.
 *        - With a date it sets that and leaves the time of day running. A two digit year is 20yy.
 *        - With a time behind the date it sets both. Seconds left out are the ones running now.
 * @param argc Number of command arguments.
 * @param argv Array of command argument strings.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR, or PIF_LOG_CMD_INVALID_ARG for a date or a time the clock will not take.
 */
int pifLog_CmdDate(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

/**
 * @brief Built-in command for printing the task information.
 * @param argc Number of command arguments.
 * @param argv Array of command argument strings.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR.
 */
int pifLog_CmdPrintTask(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

/**
 * @brief Built-in command for printing the status of the log switches and the task load. It also sets a
 *        switch on or off. Add it to the table as { "status", pifLog_CmdSetStatus, "Log status", "[<switch> <0|1>]" }.
 *        - Without arguments it prints the task load, the error code and the switches.
 * @param argc Number of command arguments.
 * @param argv Array of command argument strings.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR, or an error code for a bad argument.
 */
int pifLog_CmdSetStatus(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

#ifdef PIF_LOG_COMMAND

/**
 * @brief Built-in command for the outputs of the log. Add it to the table as
 *        { "log", pifLog_CmdLog, "Log outputs", "list | show <name> [lines] | cat <name>" }.
 *        - list: the log buffer ("ram") and the sinks, with what they hold and lost.
 *        - show: the last lines (20 by default) of the log buffer or of a readable sink.
 *        - cat: all of it.
 *        show and cat go on in the task of the log as the UART takes them, and a key stops them.
 * @param argc Number of command arguments.
 * @param argv Array of command argument strings.
 * @param p_entry The entry of the command.
 * @return PIF_LOG_CMD_NO_ERROR, or an error code for a bad argument.
 */
int pifLog_CmdLog(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

#endif

#ifdef __cplusplus
}
#endif


#endif	// PIF_LOG_H
