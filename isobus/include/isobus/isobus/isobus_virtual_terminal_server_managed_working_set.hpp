//================================================================================================
/// @file isobus_virtual_terminal_server_managed_working_set.hpp
///
/// @brief Defines a managed working set for a VT server.
/// @author Adrian Del Grosso
///
/// @copyright 2023 Adrian Del Grosso
//================================================================================================
#ifndef ISOBUS_VIRTUAL_TERMINAL_MANAGED_WORKING_SET_HPP
#define ISOBUS_VIRTUAL_TERMINAL_MANAGED_WORKING_SET_HPP

#include <array>
#include <map>
#include <mutex>
#include <thread>

#include "isobus/isobus/can_badge.hpp"
#include "isobus/isobus/can_control_function.hpp"
#include "isobus/isobus/isobus_virtual_terminal_objects.hpp"
#include "isobus/isobus/isobus_virtual_terminal_working_set_base.hpp"
#include "isobus/utility/event_dispatcher.hpp"

namespace isobus
{
	class VirtualTerminalServer;

	/// @brief Defines a managed working set.
	/// @details This class is meant to be used as the basis for a VT server.
	/// It keeps track of one active object pool.
	class VirtualTerminalServerManagedWorkingSet : public VirtualTerminalWorkingSetBase
	{
	public:
		/// @brief Enumerates the states of the processing thread for the object pool
		enum class ObjectPoolProcessingThreadState
		{
			None, ///< Thread has never been started for this working set
			Running, ///< We are currently parsing the object pool
			Success, ///< We have finished parsing the pool successfully and need to respond to the working set
			Fail, ///< The object pool is bad and we need to respond to the working set
			Joined ///< We have sent our response to the working set master and are done parsing
		};

		/// @brief Default constructor
		VirtualTerminalServerManagedWorkingSet();

		/// @brief Constructor that takes a control function to associate with this working set
		/// @param[in] associatedControlFunction The control function to associate with this working set
		VirtualTerminalServerManagedWorkingSet(std::shared_ptr<ControlFunction> associatedControlFunction);

		/// @brief Destructor
		~VirtualTerminalServerManagedWorkingSet() = default;

		/// @brief Starts a thread to parse the object pool files received since the last parse.
		/// @details ISO 11783-6 C.2.6: an update carries only the objects that change. They are parsed
		/// apart, so the pool in use keeps working, and join_parsing_thread() merges them.
		void start_parsing_thread();
		/// Replace the current pool for a Load Version operation. The caller must
		/// suspend runtime callbacks and reject the request while parsing is running.
		void replace_object_pool_data(const std::vector<std::uint8_t> &data);
		/// @brief Deletes the object pool from volatile memory. The Working Set stays connected
		/// and can send another pool (ISO 11783-6 C.2.2 c4, F.44).
		void delete_object_pool();
		/// @brief Returns if the object pool was deleted and the client has not started to send another one
		bool get_is_object_pool_deleted() const;
		/// @brief Returns if there is a parsed object pool in the object tree. It stays true while an update is parsed.
		bool get_is_object_pool_in_use() const;

		/// @brief Builds the raw object pool in use with the objects as they are now: their current
		/// attributes, values, positions and lists (ISO 11783-6 E.4).
		/// @returns The raw object pool, or an empty vector if there is none in use
		std::vector<std::uint8_t> get_current_object_pool() const;
		/// @brief Returns the objects that the last joined parse replaced or added to a pool that was in use
		const std::vector<std::uint16_t> &get_updated_object_ids() const;
		/// Server admission checks may identify a version-incompatible parsed object.
		using VirtualTerminalWorkingSetBase::set_object_pool_faulting_object_id;
		/// @brief Returns the parent of the faulting object, for the End of Object Pool response (C.2.5).
		/// @returns The first object read so far that has it as a child, or NULL_OBJECT_ID if there is none
		std::uint16_t get_object_pool_faulting_object_parent_id();

		/// @brief Joins the parsing thread. If it succeeded, merges the received objects into the object pool.
		void join_parsing_thread();

		/// @brief Returns if any object pools are being managed for this working set master
		/// @returns true if at least 1 object pool has been received for this working set master, otherwise false
		bool get_any_object_pools() const;

		/// @brief Returns the state of object pool processing, useful when parsing the object pool
		/// on its own thread.
		/// @returns The state of object pool processing
		ObjectPoolProcessingThreadState get_object_pool_processing_state();

		/// @brief Returns the control function that is the working set master
		/// @returns The control function that is the working set master
		std::shared_ptr<ControlFunction> get_control_function() const;
		bool is_master(const std::shared_ptr<ControlFunction> &controlFunction) const;
		bool contains_control_function(const std::shared_ptr<ControlFunction> &controlFunction) const;
		void configure_members(std::uint8_t totalMemberCount);
		bool add_member(NAME memberName);
		std::uint8_t get_expected_member_count() const;
		const std::vector<NAME> &get_member_names() const;
		void set_version(std::uint8_t value);
		std::uint8_t get_version() const;

		/// @brief Returns the working set maintenance message timestamp
		/// @returns The working set maintenance message timestamp in milliseconds
		std::uint32_t get_working_set_maintenance_message_timestamp_ms() const;

		/// @brief Sets the timestamp for when we sent the maintenance message timestamp
		/// @param[in] value New timestamp value in milliseconds
		void set_working_set_maintenance_message_timestamp_ms(std::uint32_t value);

		/// @brief Saves an event callback handle for the lifetime of this object
		/// which is useful for keeping track of callback lifetimes in a VT server
		/// @param[in] callbackHandle The event callback handle to save
		void save_callback_handle(isobus::EventCallbackHandle callbackHandle);

		/// @brief Clears all event callback handles for the this working set
		/// which is useful if you want to stop drawing this working set
		void clear_callback_handles();

		/// @brief Tells the server where this pool originated from.
		/// @returns True if this pool was loaded via a Load Version Command, otherwise false (transferred normally)
		bool get_was_object_pool_loaded_from_non_volatile_memory() const;

		/// @brief Tells the server where this pool originated from.
		/// @param[in] value True if this pool was loaded via a Load Version Command, otherwise false (transferred normally)
		void set_was_object_pool_loaded_from_non_volatile_memory(bool value, CANLibBadge<VirtualTerminalServer>);

		std::uint8_t get_pending_load_version_response_function() const;
		void set_pending_load_version_response_function(std::uint8_t value, CANLibBadge<VirtualTerminalServer>);

		/// @brief Sets the object ID of the currently focused object
		/// @param[in] objectID The object ID to set as the focused object
		void set_object_focus(std::uint16_t objectID, bool openForInput = false);

		/// @brief Returns the object ID of the currently focused object
		/// @returns The object ID of the currently focused object
		std::uint16_t get_object_focus() const;

		/// @brief Returns whether the focused object is currently open for input.
		bool get_is_object_open_for_input() const;

		/// @brief Sets the timestamp for when we received the last auxiliary input maintenance message
		/// from the client.
		/// @param[in] value New timestamp value in milliseconds
		void set_auxiliary_input_maintenance_timestamp_ms(std::uint32_t value);

		/// @brief Returns the timestamp for when we received the last auxiliary input maintenance message
		/// from the client.
		/// @returns The timestamp for when we received the last auxiliary input maintenance message
		std::uint32_t get_auxiliary_input_maintenance_timestamp_ms() const;
		void set_auxiliary_input_state(std::uint16_t modelIdentificationCode,
		                               std::uint8_t status,
		                               std::uint32_t timestampMs);
		std::uint16_t get_auxiliary_input_model_identification_code() const;
		std::uint8_t get_auxiliary_input_status() const;

		/// @brief Marks the working set for deletion/deactivation by the server.
		/// The server will call this when object pool deletion is requested for this working set
		/// by the appropriate working set master.
		void request_deletion();

		/// @brief Returns if the server has marked this working set for deletion
		/// @returns true if the working set should be deleted, otherwise false
		bool is_deletion_requested() const;

		/// @brief Set the IOP size used for download percentage calculations
		/// @param[in] newIopSize IOP size in bytes
		void set_iop_size(std::uint32_t newIopSize);

		/// @brief Function to retrieve the IOP load progress
		/// @returns state of the IOP loading in percentage (0-100.0). Returns 0 if the IOP size is not set.
		float iop_load_percentage() const;

		/// @brief Function to check the IOP loading state
		/// @returns returns true if the IOP size is known but the transfer is not finished
		bool is_object_pool_transfer_in_progress() const;

		/// Transfer exceeded the VT memory budget; no further chunks may be stored.
		bool get_pool_transfer_out_of_memory() const { return poolTransferOutOfMemory; }
		void set_pool_transfer_out_of_memory() { poolTransferOutOfMemory = true; }

	private:
		/// @brief Objects received and parsed apart from the pool in use
		struct ReceivedObjects : public VirtualTerminalWorkingSetBase
		{
			using VirtualTerminalWorkingSetBase::currentIopFile;
			using VirtualTerminalWorkingSetBase::faultingObjectID;
			using VirtualTerminalWorkingSetBase::faultingObjectType;
			using VirtualTerminalWorkingSetBase::objectRecords;
			using VirtualTerminalWorkingSetBase::parse_next_object;
			using VirtualTerminalWorkingSetBase::specialControlsID;
			using VirtualTerminalWorkingSetBase::vtObjectTree;
			using VirtualTerminalWorkingSetBase::workingSetID;
			std::vector<std::pair<std::uint8_t *, std::uint32_t>> files; ///< Raw data to parse. The bytes do not move if more files arrive
			std::size_t firstFile = 0; ///< Index in iopFilesRawData of files[0]
		};

		/// @brief Moves the received objects into the object tree
		void merge_received_objects();

		/// @brief Parses a single record apart from the pool
		/// @param[in] record The record of an object in the pool
		/// @returns The object as it was when it was received, or nullptr
		std::shared_ptr<VTObject> parse_record(std::vector<std::uint8_t> record) const;

		/// @brief Leaves in iopFilesRawData a single file with the last record of each object,
		/// followed by the files that were not parsed yet
		void compact_raw_data();

		/// @brief Forgets the object pool and everything received for the next one
		void clear_object_pool();

		/// @brief Sets the object pool processing state to a new value
		/// @param[in] value The new state of processing the object pool
		void set_object_pool_processing_state(ObjectPoolProcessingThreadState value);

		/// @brief The object pool processing thread will execute this function when it runs
		void worker_thread_function();

		std::unique_ptr<std::thread> objectPoolProcessingThread = nullptr; ///< A thread to process the object pool with, since that can be fairly time consuming.
		std::uint16_t faultingObjectParentID = NULL_OBJECT_ID; ///< Parent found among the received objects, kept after they are discarded
		std::unique_ptr<ReceivedObjects> receivedObjects; ///< What the processing thread is parsing
		std::vector<std::uint16_t> updatedObjectIDs; ///< Objects changed by the last update of a pool in use
		std::size_t parsedIopFileCount = 0; ///< Files at the start of iopFilesRawData that are already in the object tree
		bool objectPoolInUse = false; ///< The object tree holds a parsed pool
		bool objectPoolDeleted = false; ///< The pool was deleted and the client has not sent anything else
		std::shared_ptr<ControlFunction> workingSetControlFunction = nullptr; ///< Stores the control function associated with this working set
		std::vector<NAME> memberNames;
		std::uint8_t expectedMemberCount = 1;
		std::uint8_t workingSetVersion = 0;
		std::vector<isobus::EventCallbackHandle> callbackHandles; ///< A convenient way to associate callback handles to a working set
		ObjectPoolProcessingThreadState processingState = ObjectPoolProcessingThreadState::None; ///< Stores the state of processing the object pool
		std::uint32_t workingSetMaintenanceMessageTimestamp_ms = 0; ///< A timestamp (in ms) to track sending of the maintenance message
		std::uint32_t auxiliaryInputMaintenanceMessageTimestamp_ms = 0; ///< A timestamp (in ms) to track if/when the working set sent an auxiliary input maintenance message
		std::uint16_t auxiliaryInputModelIdentificationCode = 0xFFFF;
		std::uint8_t auxiliaryInputStatus = 0;
		std::uint16_t focusedObject = NULL_OBJECT_ID; ///< Stores the object ID of the currently focused object
		bool focusedObjectOpenForInput = false; ///< True while the focused input object is being edited
		bool wasLoadedFromNonVolatileMemory = false; ///< Used to tell the server how this object pool was obtained
		std::uint8_t pendingLoadVersionResponseFunction = 0; ///< D1 or D5 response to send after parsing
		bool poolTransferOutOfMemory = false;
		bool workingSetDeletionRequested = false; ///< Used to tell the server to delete this working set
	};
} // namespace isobus

#endif // ISOBUS_VIRTUAL_TERMINAL_MANAGED_WORKING_SET_HPP
