// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_can.h
 * @brief CAN and CAN FD frame driver.
 *
 * PifCan queues frames between the hardware and the tasks. The hardware driver hands each received frame to
 * pifCan_PutRxFrame() and sends the frames that act_send_frame is given.
 *
 * A layer above, such as PifCanStream, joins as a PifCanClient: received frames are offered to the clients
 * in the order they were added, and the first that takes one keeps it. A frame no client takes goes to
 * evt_receive.
 */
#ifndef PIF_CAN_H
#define PIF_CAN_H


#include "core/pif_ring_data.h"
#include "core/pif_task_manager.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_CAN)
	#define COLLECT_SIGNAL_CAN	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_CAN is too
	#include "monitor/pif_collect_signal.h"
#endif


/// Largest data of a frame. 8 is enough when only Classic CAN is used, and saves memory in every queue.
#ifndef PIF_CAN_MAX_DATA_SIZE
#define PIF_CAN_MAX_DATA_SIZE		64
#endif

#define PIF_CAN_STD_ID_MASK			0x7FFUL	///< Bits of an 11 bit standard ID
#define PIF_CAN_EXT_ID_MASK			0x1FFFFFFFUL	///< Bits of a 29 bit extended ID


/**
 * @brief Flags of a frame, ORed together in PifCanFrame.flags.
 */
typedef enum EnPifCanFlag
{
	CAN_F_NONE			= 0,	///< Classic CAN data frame with an 11 bit ID
	CAN_F_EXTENDED		= 1,	///< 29 bit ID, otherwise 11 bit
	CAN_F_RTR			= 2,	///< Remote frame, Classic CAN only
	CAN_F_FD			= 4,	///< CAN FD frame
	CAN_F_BRS			= 8		///< Bit rate switch in the data phase, CAN FD only
} PifCanFlag;

/**
 * @brief Error state of the CAN controller, as the hardware reports it to pifCan_SigBusState().
 */
typedef enum EnPifCanBusState
{
	CBS_ERROR_ACTIVE	= 0,	///< Normal operation
	CBS_ERROR_PASSIVE	= 1,	///< Many errors: the controller still works but sends passive error flags
	CBS_BUS_OFF			= 2	///< Too many errors: the controller has left the bus
} PifCanBusState;

#ifdef COLLECT_SIGNAL_CAN

/**
 * @brief Signals of a CAN controller for pifCan_SetCsFlag() and pifCan_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifCanCsFlag
{
	CN_CSF_OFF			= 0,

	CN_CSF_STATE_IDX	= 0,	///< _bus_state, PifCanBusState
	CN_CSF_TX_IDX		= 1,	///< ON while the send queue holds frames
	CN_CSF_RX_IDX		= 2,	///< ON while the receive queue holds frames

	CN_CSF_STATE_BIT	= 1,
	CN_CSF_TX_BIT		= 2,
	CN_CSF_RX_BIT		= 4,
	CN_CSF_ALL_BIT		= 7,

	CN_CSF_COUNT		= 3
} PifCanCsFlag;

#ifdef PIF_USE_TAG
/// Tags evt_cs_tag may give at most.
#ifndef PIF_CAN_CS_TAG_MAX
#define PIF_CAN_CS_TAG_MAX			4
#endif
#endif

#endif	// COLLECT_SIGNAL_CAN

/**
 * @class StPifCanFrame
 * @brief One CAN or CAN FD frame.
 */
typedef struct StPifCanFrame
{
	uint32_t id;	///< Standard (11 bit) or extended (29 bit) ID, by CAN_F_EXTENDED
	uint8_t flags;		///< PifCanFlag
	uint8_t length;		///< 0 to 8, and with CAN_F_FD also 12, 16, 20, 24, 32, 48 or 64
	uint8_t data[PIF_CAN_MAX_DATA_SIZE];	///< The first length bytes are used
} PifCanFrame;

struct StPifCan;
typedef struct StPifCan PifCan;

struct StPifCanClient;
typedef struct StPifCanClient PifCanClient;

/**
 * @brief Hands one frame to the hardware.
 *
 * Returns FALSE when the hardware cannot take one now. The frame stays queued and is tried again after one frame
 * time, or earlier on pifCan_SigTxComplete().
 */
typedef BOOL (*PifActCanSendFrame)(PifCan *p_can, const PifCanFrame *p_frame);

/**
 * @brief Gets a received frame that no client takes.
 */
typedef void (*PifEvtCanReceive)(PifCan *p_can, const PifCanFrame *p_frame);
/**
 * @brief Gets the new error state of the controller.
 */
typedef void (*PifEvtCanBusState)(PifCan *p_can, PifCanBusState state);

#ifdef PIF_USE_COMM_TAP
/**
 * @brief Gets a frame the controller received or handed to the hardware, in the context that moved it, an
 *        interrupt included. It must return quickly.
 */
typedef void (*PifEvtCanTap)(PifCan *p_can, PifTapDir dir, const PifCanFrame *p_frame);
#endif

#if defined(COLLECT_SIGNAL_CAN) && defined(PIF_USE_TAG)
/**
 * @brief Gives the tags of the frame that turns CN_CSF_TX or CN_CSF_RX on, in the order of the tag set of the
 *        signal (pifCan_SetCsTagSet()). Called from pifCan_SendFrame(), or from pifCan_PutRxFrame() and so maybe
 *        an interrupt. It must return quickly.
 * @param flag CN_CSF_TX_BIT or CN_CSF_RX_BIT.
 * @param p_tags Room for PIF_CAN_CS_TAG_MAX values.
 * @return Tags given.
 */
typedef uint8_t (*PifEvtCanCsTag)(PifCan *p_can, PifCanCsFlag flag, const PifCanFrame *p_frame, uint32_t *p_tags);
#endif

/**
 * @brief Offers a received frame to a client in the RX task.
 *
 * Returns TRUE when the client takes the frame. Then it is offered to no other client.
 */
typedef BOOL (*PifEvtCanClientReceive)(PifCanClient *p_client, const PifCanFrame *p_frame);
/**
 * @brief Called in the RX or TX task of the controller for a client.
 *
 * Returns the time in microseconds after which it is to be called again, or 0 when there is no need.
 */
typedef uint32_t (*PifEvtCanClientTask)(PifCanClient *p_client);

/**
 * @class StPifCanClient
 * @brief Hooks of a layer above PifCan. Embed it in that layer and add it with pifCan_AddClient().
 *        Each event may be NULL. A client is not added or removed from inside these events.
 */
struct StPifCanClient
{
	// Public Event Function
	PifEvtCanClientReceive evt_receive;	///< Offered a received frame in the RX task. TRUE takes it.
	PifEvtCanClientTask evt_rx_done;	///< Called after the frames of each RX task run. Returns the time in us
										///< after which the RX task is to run again, or 0 for no need.
	PifEvtCanClientTask evt_sending;	///< Called in each TX task run while the bus is not off, to queue frames
										///< with pifCan_SendFrame(). Returns the time in us after which it is to
										///< be called again, or 0 for no need.

	// Private Member Variable
	PifCanClient *__p_next;
};

/**
 * @class StPifCan
 * @brief CAN controller with a receive queue, a send queue and the clients above it.
 */
struct StPifCan
{
	// Public Action Function
	PifActCanSendFrame act_send_frame;	///< Hands one frame to the hardware. FALSE when it cannot take one now.

	// Public Event Function
	PifEvtCanReceive evt_receive;		///< A received frame that no client takes.
	PifEvtCanBusState evt_bus_state;	///< Called from pifCan_SigBusState(), in its context.
#ifdef PIF_USE_COMM_TAP
	/// Gets every frame given to pifCan_PutRxFrame() (TD_RX, or TD_RX_LOST when the receive queue had no
	/// room) and every frame act_send_frame took (TD_TX). May be NULL.
	PifEvtCanTap evt_tap;
	PifContext *p_tap_context;			///< For the owner of evt_tap
#endif
#if defined(COLLECT_SIGNAL_CAN) && defined(PIF_USE_TAG)
	/// Tags of the frame that turns CN_CSF_TX or CN_CSF_RX on, for a signal with a tag set. NULL: no tags.
	PifEvtCanCsTag evt_cs_tag;
#endif

	// Read-only Member Variable
	PifId _id;	///< Instance ID
	uint32_t _bitrate;					///< Nominal bit rate.
	uint32_t _data_bitrate;				///< Bit rate of the data phase of a frame with CAN_F_BRS.
	PifCanBusState _bus_state;	///< Last error state given to pifCan_SigBusState()
	uint16_t _rx_lost;					///< Frames dropped because the receive queue was full.
	PifTask *_p_rx_task;	///< Task added by pifCan_AttachRxTask(), or NULL
	PifTask *_p_tx_task;	///< Task added by pifCan_AttachTxTask(), or NULL

	// Private Member Variable
	PifRingData __rx_queue;				///< Of PifCanFrame. Written by pifCan_PutRxFrame(), read by the RX task.
	PifRingData __tx_queue;				///< Of PifCanFrame. Written and read in task context.
	PifCanClient *__p_clients;
#ifdef COLLECT_SIGNAL_CAN
	PifCollectSignalChannel __cs[CN_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes a CAN controller and allocates its queues.
 * @param p_owner Pointer to the CAN object.
 * @param id Logical ID, or PIF_ID_AUTO.
 * @param bitrate Nominal bit rate in bit/s.
 * @param data_bitrate Bit rate of the CAN FD data phase in bit/s, or 0 when it is the nominal one.
 * @param rx_count Frames the receive queue holds.
 * @param tx_count Frames the send queue holds.
 * @return TRUE on success, FALSE with pif_error set otherwise.
 */
BOOL pifCan_Init(PifCan *p_owner, PifId id, uint32_t bitrate, uint32_t data_bitrate, uint16_t rx_count,
		uint16_t tx_count);

/**
 * @brief Removes the tasks and frees the queues. The clients must be removed first.
 * @param p_owner Pointer to the CAN object.
 */
void pifCan_Clear(PifCan *p_owner);

/**
 * @brief Records new bit rates after the hardware has been changed to them. pifCan_GetFrameTime() uses them.
 * @param p_owner Pointer to the CAN object.
 * @param bitrate Nominal bit rate in bit/s.
 * @param data_bitrate Bit rate of the CAN FD data phase in bit/s, or 0 when it is the nominal one.
 * @return TRUE on success, FALSE when bitrate is 0.
 */
BOOL pifCan_SetBitrate(PifCan *p_owner, uint32_t bitrate, uint32_t data_bitrate);

/**
 * @brief Adds the task that takes received frames from the queue to the clients and evt_receive.
 * @param p_owner Pointer to the CAN object.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param mode Task mode. pifCan_PutRxFrame() triggers the task, so TM_EXTERNAL with no period is enough.
 * @param period Task period.
 * @param name Task name, or NULL for "CanRx".
 * @return The task, or NULL with pif_error set.
 */
PifTask *pifCan_AttachRxTask(PifCan *p_owner, PifId id, PifTaskMode mode, uint32_t period, const char *name);

/**
 * @brief Adds the task that lets the clients queue frames and hands queued frames to act_send_frame.
 * @param p_owner Pointer to the CAN object.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param mode Task mode. A client that never calls pifCan_TriggerTx() needs TM_PERIOD.
 * @param period Task period.
 * @param name Task name, or NULL for "CanTx".
 * @return The task, or NULL with pif_error set.
 */
PifTask *pifCan_AttachTxTask(PifCan *p_owner, PifId id, PifTaskMode mode, uint32_t period, const char *name);

/**
 * @brief Queues a frame to send. Not from an interrupt: the clients write the same queue from the TX task.
 * @param p_owner Pointer to the CAN object.
 * @param p_frame Frame to send. It is copied.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a frame that cannot exist, or with
 *         E_OVERFLOW_BUFFER when the send queue is full.
 */
BOOL pifCan_SendFrame(PifCan *p_owner, const PifCanFrame *p_frame);

/**
 * @brief Gets how many more frames the send queue can take.
 * @param p_owner Pointer to the CAN object.
 * @return Free frames in the send queue.
 */
uint16_t pifCan_GetTxRemain(PifCan *p_owner);

/**
 * @brief Asks the TX task to run soon, for a client that has something new to send. Safe to call from an
 *        interrupt.
 * @param p_owner Pointer to the CAN object.
 */
void pifCan_TriggerTx(PifCan *p_owner);

/**
 * @brief Queues a received frame. The hardware driver calls it, from an interrupt if it likes.
 * @param p_owner Pointer to the CAN object.
 * @param p_frame Received frame. It is copied.
 * @return TRUE on success. FALSE when the frame is too long or the queue is full; a full queue counts the
 *         frame in _rx_lost.
 */
BOOL pifCan_PutRxFrame(PifCan *p_owner, const PifCanFrame *p_frame);

/**
 * @brief Tells that the hardware can take another frame, so that the send queue moves on without waiting
 *        for the period. Safe to call from an interrupt.
 * @param p_owner Pointer to the CAN object.
 */
void pifCan_SigTxComplete(PifCan *p_owner);

/**
 * @brief Records the error state reported by the hardware and calls evt_bus_state when it changes.
 *        The TX task neither sends nor calls the clients while the bus is off.
 * @param p_owner Pointer to the CAN object.
 * @param state New error state.
 */
void pifCan_SigBusState(PifCan *p_owner, PifCanBusState state);

/**
 * @brief Gets the time a frame takes on the bus. Bit stuffing is not counted.
 * @param p_owner Pointer to the CAN object.
 * @param flags PifCanFlag of the frame.
 * @param length Data length of the frame.
 * @return Time in us.
 */
uint32_t pifCan_GetFrameTime(PifCan *p_owner, uint8_t flags, uint8_t length);

/**
 * @brief Converts a DLC code to a data length, by the CAN FD table. Codes above 8 mean 8 in Classic CAN.
 * @param dlc DLC code, 0 to 15.
 * @return Data length in bytes.
 */
uint8_t pifCan_DlcToLength(uint8_t dlc);

/**
 * @brief Converts a data length to the smallest DLC code that holds it. A hardware driver pads the data up to
 *        pifCan_DlcToLength() of the result.
 * @param length Data length in bytes, up to 64.
 * @return DLC code, 0 to 15.
 */
uint8_t pifCan_LengthToDlc(uint8_t length);

/**
 * @brief Adds a client after those added before it, which are offered each received frame first.
 * @param p_owner Pointer to the CAN object.
 * @param p_client Client to add. Its events are set before or after, but before the tasks next run.
 * @return TRUE on success, FALSE with E_ALREADY_ATTACHED when it is already added.
 */
BOOL pifCan_AddClient(PifCan *p_owner, PifCanClient *p_client);

/**
 * @brief Removes a client. Nothing happens when it is not added.
 * @param p_owner Pointer to the CAN object.
 * @param p_client Client to remove.
 */
void pifCan_RemoveClient(PifCan *p_owner, PifCanClient *p_client);

#ifdef COLLECT_SIGNAL_CAN

/**
 * @brief Adds the selected signals of the CAN controller to pifCollectSignal as channels.
 * @param p_owner Pointer to the CAN object.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifCan_SetCsFlag(PifCan *p_owner, uint8_t index, PifCanCsFlag flag);

/**
 * @brief Removes the selected signals of the CAN controller from pifCollectSignal.
 * @param p_owner Pointer to the CAN object.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifCan_ResetCsFlag(PifCan *p_owner, uint8_t index, PifCanCsFlag flag);

#ifdef PIF_USE_TAG

/**
 * @brief Gives CN_CSF_TX or CN_CSF_RX a tag set. The frame that turns the signal on then carries the tags
 *        evt_cs_tag gives. Set it before a capture starts.
 * @param p_owner Pointer to the CAN object.
 * @param flag Bit mask of the signals: CN_CSF_TX_BIT and CN_CSF_RX_BIT, others are ignored.
 * @param p_set A set kept in flash (PifTagSet of pif-pro), or NULL for none.
 */
void pifCan_SetCsTagSet(PifCan *p_owner, PifCanCsFlag flag, const struct StPifTagSet *p_set);

#endif	// PIF_USE_TAG

#endif	// COLLECT_SIGNAL_CAN

#ifdef __cplusplus
}
#endif


#endif  // PIF_CAN_H
