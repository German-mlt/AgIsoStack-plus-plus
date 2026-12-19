//================================================================================================
/// @file isobus_virtual_terminal_server_managed_working_set.cpp
///
/// @brief Defines a class that manages a VT server's active working sets.
/// @author Adrian Del Grosso
///
/// @copyright 2023 Adrian Del Grosso
//================================================================================================
#include "isobus/isobus/isobus_virtual_terminal_server_managed_working_set.hpp"

#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/isobus/can_stack_logger.hpp"
#include "isobus/utility/to_string.hpp"

#include <algorithm>
#include <cstring>

namespace isobus
{
	VirtualTerminalServerManagedWorkingSet::VirtualTerminalServerManagedWorkingSet()
	{
		LOG_INFO("[WS]: New VT Server Object Created with no associated control function");
	}

	VirtualTerminalServerManagedWorkingSet::VirtualTerminalServerManagedWorkingSet(std::shared_ptr<ControlFunction> associatedControlFunction) :
	  workingSetControlFunction(associatedControlFunction)
	{
		if (nullptr != associatedControlFunction)
		{
			LOG_INFO("[WS]: New VT Server Object Created for CF " + to_string(static_cast<int>(associatedControlFunction->get_NAME().get_full_name())));
		}
		else
		{
			LOG_INFO("[WS]: New VT Server Object Created with no associated control function");
		}
	}

	void VirtualTerminalServerManagedWorkingSet::start_parsing_thread()
	{
		if (nullptr == objectPoolProcessingThread)
		{
			receivedObjects.reset(new ReceivedObjects());
			receivedObjects->set_parse_policy(get_parse_policy());
			receivedObjects->workingSetID = workingSetID;
			receivedObjects->specialControlsID = specialControlsID;
			receivedObjects->firstFile = parsedIopFileCount;
			for (std::size_t i = parsedIopFileCount; i < iopFilesRawData.size(); i++)
			{
				receivedObjects->files.emplace_back(iopFilesRawData[i].data(), static_cast<std::uint32_t>(iopFilesRawData[i].size()));
			}
			// Publish ownership before launching; otherwise the previous Joined
			// state can expose the tree while a second parse is starting.
			set_object_pool_processing_state(ObjectPoolProcessingThreadState::Running);
			objectPoolProcessingThread.reset(new std::thread([this]() { worker_thread_function(); }));
		}
	}

	void VirtualTerminalServerManagedWorkingSet::replace_object_pool_data(const std::vector<std::uint8_t> &data)
	{
		clear_object_pool();
		iopSize = static_cast<std::uint32_t>(data.size());
		add_iop_raw_data(data);
	}

	void VirtualTerminalServerManagedWorkingSet::delete_object_pool()
	{
		clear_object_pool();
		objectPoolDeleted = true;
	}

	bool VirtualTerminalServerManagedWorkingSet::get_is_object_pool_deleted() const
	{
		return objectPoolDeleted && iopFilesRawData.empty() && (0 == iopSize);
	}

	bool VirtualTerminalServerManagedWorkingSet::get_is_object_pool_in_use() const
	{
		return objectPoolInUse;
	}

	const std::vector<std::uint16_t> &VirtualTerminalServerManagedWorkingSet::get_updated_object_ids() const
	{
		return updatedObjectIDs;
	}

	void VirtualTerminalServerManagedWorkingSet::clear_object_pool()
	{
		if ((nullptr != objectPoolProcessingThread) && (objectPoolProcessingThread->joinable()))
		{
			objectPoolProcessingThread->join();
		}
		objectPoolProcessingThread = nullptr;
		receivedObjects = nullptr;
		updatedObjectIDs.clear();
		objectPoolInUse = false;
		objectPoolDeleted = false;
		vtObjectTree.clear();
		iopFilesRawData.clear();
		objectRecords.clear();
		clear_parse_issues();
		parsedIopFileCount = 0;
		transferredIopSize = 0;
		iopSize = 0;
		workingSetID = NULL_OBJECT_ID;
		specialControlsID = NULL_OBJECT_ID;
		faultingObjectID = NULL_OBJECT_ID;
		faultingObjectParentID = NULL_OBJECT_ID;
		selectedColourMap = NULL_OBJECT_ID;
		selectedColourPalette = NULL_OBJECT_ID;
		workingSetColourTable = VTColourTable();
		focusedObject = NULL_OBJECT_ID;
		focusedObjectOpenForInput = false;
		poolTransferOutOfMemory = false;
		wasLoadedFromNonVolatileMemory = false;
		pendingLoadVersionResponseFunction = 0;
		set_object_pool_processing_state(ObjectPoolProcessingThreadState::None);
	}

	static std::uint16_t find_parent(const std::map<std::uint16_t, std::shared_ptr<VTObject>> &objects, std::uint16_t objectID)
	{
		for (const auto &object : objects)
		{
			for (std::uint16_t i = 0; (nullptr != object.second) && (NULL_OBJECT_ID != objectID) && (i < object.second->get_number_children()); i++)
			{
				if (objectID == object.second->get_child_id(i))
				{
					return object.first;
				}
			}
		}
		return NULL_OBJECT_ID;
	}

	std::uint16_t VirtualTerminalServerManagedWorkingSet::get_object_pool_faulting_object_parent_id()
	{
		// The pool in use also counts: an update brings only the objects that change
		return (NULL_OBJECT_ID != faultingObjectParentID) ? faultingObjectParentID : find_parent(vtObjectTree, get_object_pool_faulting_object_id());
	}

	void VirtualTerminalServerManagedWorkingSet::join_parsing_thread()
	{
		if ((nullptr != objectPoolProcessingThread) && (objectPoolProcessingThread->joinable()))
		{
			objectPoolProcessingThread->join();
			objectPoolProcessingThread = nullptr;
			updatedObjectIDs.clear();
			faultingObjectParentID = NULL_OBJECT_ID;
			if (ObjectPoolProcessingThreadState::Success == get_object_pool_processing_state())
			{
				merge_received_objects();
			}
			else
			{
				take_parse_issues(*receivedObjects);
				faultingObjectParentID = find_parent(receivedObjects->vtObjectTree, get_object_pool_faulting_object_id());
			}
			receivedObjects = nullptr;
			set_object_pool_processing_state(ObjectPoolProcessingThreadState::Joined);
		}
	}

	void VirtualTerminalServerManagedWorkingSet::merge_received_objects()
	{
		take_parse_issues(*receivedObjects);
		const bool specialControlsReceived = receivedObjects->vtObjectTree.end() != receivedObjects->vtObjectTree.find(receivedObjects->specialControlsID);
		for (auto &received : receivedObjects->vtObjectTree)
		{
			if (objectPoolInUse)
			{
				updatedObjectIDs.push_back(received.first);
			}
			vtObjectTree[received.first] = received.second;
		}
		for (const auto &record : receivedObjects->objectRecords)
		{
			objectRecords[record.first] = record.second;
		}
		parsedIopFileCount = receivedObjects->firstFile + receivedObjects->files.size();
		workingSetID = receivedObjects->workingSetID;
		specialControlsID = receivedObjects->specialControlsID;
		if (specialControlsReceived)
		{
			apply_working_set_special_controls();
		}
		if (!updatedObjectIDs.empty())
		{
			compact_raw_data();
		}
		objectPoolInUse = true;
	}

	void VirtualTerminalServerManagedWorkingSet::compact_raw_data()
	{
		std::vector<std::uint8_t> objects;
		for (auto &entry : objectRecords)
		{
			auto &record = entry.second;
			const auto begin = iopFilesRawData[record.file].begin() + static_cast<std::ptrdiff_t>(record.offset);
			record.file = 0;
			record.offset = objects.size();
			objects.insert(objects.end(), begin, begin + static_cast<std::ptrdiff_t>(record.length));
		}
		iopFilesRawData.erase(iopFilesRawData.begin(), iopFilesRawData.begin() + static_cast<std::ptrdiff_t>(parsedIopFileCount));
		iopFilesRawData.insert(iopFilesRawData.begin(), std::move(objects));
		parsedIopFileCount = 1;
	}

	bool VirtualTerminalServerManagedWorkingSet::get_any_object_pools() const
	{
		return (!iopFilesRawData.empty());
	}

	VirtualTerminalServerManagedWorkingSet::ObjectPoolProcessingThreadState VirtualTerminalServerManagedWorkingSet::get_object_pool_processing_state()
	{
		const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		return processingState;
	}

	std::shared_ptr<ControlFunction> VirtualTerminalServerManagedWorkingSet::get_control_function() const
	{
		return workingSetControlFunction;
	}

	bool VirtualTerminalServerManagedWorkingSet::is_master(const std::shared_ptr<ControlFunction> &controlFunction) const
	{
		return controlFunction && workingSetControlFunction &&
		       controlFunction->get_NAME() == workingSetControlFunction->get_NAME();
	}

	bool VirtualTerminalServerManagedWorkingSet::contains_control_function(const std::shared_ptr<ControlFunction> &controlFunction) const
	{
		if (is_master(controlFunction)) return true;
		return controlFunction && std::find(memberNames.begin(), memberNames.end(), controlFunction->get_NAME()) != memberNames.end();
	}

	void VirtualTerminalServerManagedWorkingSet::configure_members(std::uint8_t totalMemberCount)
	{
		expectedMemberCount = totalMemberCount;
		memberNames.clear();
	}

	bool VirtualTerminalServerManagedWorkingSet::add_member(NAME memberName)
	{
		if ((memberNames.size() + 1 >= expectedMemberCount) ||
		    (std::find(memberNames.begin(), memberNames.end(), memberName) != memberNames.end())) return false;
		memberNames.push_back(memberName);
		return true;
	}

	std::uint8_t VirtualTerminalServerManagedWorkingSet::get_expected_member_count() const { return expectedMemberCount; }
	const std::vector<NAME> &VirtualTerminalServerManagedWorkingSet::get_member_names() const { return memberNames; }
	void VirtualTerminalServerManagedWorkingSet::set_version(std::uint8_t value)
	{
		// ISO 11783-6 G.3: FF denotes VT version 2 and prior.
		workingSetVersion = (value == 0xFF) ? 2 : value;
	}
	std::uint8_t VirtualTerminalServerManagedWorkingSet::get_version() const { return workingSetVersion; }

	std::uint32_t VirtualTerminalServerManagedWorkingSet::get_working_set_maintenance_message_timestamp_ms() const
	{
		return workingSetMaintenanceMessageTimestamp_ms;
	}

	void VirtualTerminalServerManagedWorkingSet::set_working_set_maintenance_message_timestamp_ms(std::uint32_t value)
	{
		workingSetMaintenanceMessageTimestamp_ms = value;
	}

	void VirtualTerminalServerManagedWorkingSet::save_callback_handle(isobus::EventCallbackHandle callbackHandle)
	{
		callbackHandles.push_back(callbackHandle);
	}

	void VirtualTerminalServerManagedWorkingSet::clear_callback_handles()
	{
		callbackHandles.clear();
	}

	bool VirtualTerminalServerManagedWorkingSet::get_was_object_pool_loaded_from_non_volatile_memory() const
	{
		return wasLoadedFromNonVolatileMemory;
	}

	void VirtualTerminalServerManagedWorkingSet::set_was_object_pool_loaded_from_non_volatile_memory(bool value, CANLibBadge<VirtualTerminalServer>)
	{
		wasLoadedFromNonVolatileMemory = value;
	}

	std::uint8_t VirtualTerminalServerManagedWorkingSet::get_pending_load_version_response_function() const
	{
		return pendingLoadVersionResponseFunction;
	}

	void VirtualTerminalServerManagedWorkingSet::set_pending_load_version_response_function(std::uint8_t value, CANLibBadge<VirtualTerminalServer>)
	{
		pendingLoadVersionResponseFunction = value;
	}

	void VirtualTerminalServerManagedWorkingSet::set_object_focus(std::uint16_t objectID, bool openForInput)
	{
		focusedObject = objectID;
		focusedObjectOpenForInput = (NULL_OBJECT_ID != objectID) && openForInput;
	}

	std::uint16_t VirtualTerminalServerManagedWorkingSet::get_object_focus() const
	{
		return focusedObject;
	}

	bool VirtualTerminalServerManagedWorkingSet::get_is_object_open_for_input() const
	{
		return focusedObjectOpenForInput;
	}

	void VirtualTerminalServerManagedWorkingSet::set_auxiliary_input_maintenance_timestamp_ms(std::uint32_t value)
	{
		auxiliaryInputMaintenanceMessageTimestamp_ms = value;
	}

	std::uint32_t VirtualTerminalServerManagedWorkingSet::get_auxiliary_input_maintenance_timestamp_ms() const
	{
		return auxiliaryInputMaintenanceMessageTimestamp_ms;
	}

	void VirtualTerminalServerManagedWorkingSet::set_auxiliary_input_state(
	  std::uint16_t modelIdentificationCode, std::uint8_t status, std::uint32_t timestampMs)
	{
		auxiliaryInputModelIdentificationCode = modelIdentificationCode;
		auxiliaryInputStatus = status;
		auxiliaryInputMaintenanceMessageTimestamp_ms = timestampMs;
	}

	std::uint16_t VirtualTerminalServerManagedWorkingSet::get_auxiliary_input_model_identification_code() const
	{
		return auxiliaryInputModelIdentificationCode;
	}

	std::uint8_t VirtualTerminalServerManagedWorkingSet::get_auxiliary_input_status() const
	{
		return auxiliaryInputStatus;
	}

	void VirtualTerminalServerManagedWorkingSet::request_deletion()
	{
		workingSetDeletionRequested = true;
	}

	bool VirtualTerminalServerManagedWorkingSet::is_deletion_requested() const
	{
		return workingSetDeletionRequested;
	}

	void VirtualTerminalServerManagedWorkingSet::set_iop_size(std::uint32_t newIopSize)
	{
		const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		iopSize = newIopSize;
	}

	float VirtualTerminalServerManagedWorkingSet::iop_load_percentage() const
	{
		if (processingState != ObjectPoolProcessingThreadState::None || transferredIopSize > iopSize)
		{
			return 100.0f;
		}

		if (0 == iopSize)
		{
			return 0.0f;
		}

		// if IOP transfer is not completed check if there is an ongoing IOP transfer to us
		auto sessions = CANNetworkManager::CANNetwork.get_active_transport_protocol_sessions(0);
		auto currentTransferredIopSize = transferredIopSize;
		for (const auto &session : sessions)
		{
			if (session->get_source()->get_address() == get_control_function()->get_address() &&
			    (static_cast<std::uint32_t>(CANLibParameterGroupNumber::ECUtoVirtualTerminal) == session->get_parameter_group_number()) &&
			    (session->get_data().size() >= 1) &&
			    (session->get_data().get_byte(0) == 0x11)) // ObjectPoolTransferMessage
			{
				currentTransferredIopSize += session->get_total_bytes_transferred();
			}
		}

		if (currentTransferredIopSize > iopSize)
		{
			return 100.0f;
		}
		return (static_cast<float>(currentTransferredIopSize) / static_cast<float>(iopSize)) * 100.0f;
	}

	void VirtualTerminalServerManagedWorkingSet::set_object_pool_processing_state(ObjectPoolProcessingThreadState value)
	{
		const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		processingState = value;
	}

	void VirtualTerminalServerManagedWorkingSet::worker_thread_function()
	{
		// An End of Object Pool with nothing new confirms again the pool in use (C.2.2 c3: the client
		// repeats it when it missed the response). Without a pool it is an error.
		bool success = !receivedObjects->files.empty() || objectPoolInUse;

		LOG_INFO("[WS]: Beginning parsing of object pool. This pool has " +
		         isobus::to_string(static_cast<int>(receivedObjects->files.size())) +
		         " IOP components.");
		for (std::size_t i = 0; success && (i < receivedObjects->files.size()); i++)
		{
			receivedObjects->currentIopFile = receivedObjects->firstFile + i;
			success = receivedObjects->parse_iop_into_objects(receivedObjects->files[i].first, receivedObjects->files[i].second);
		}

		{
			const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
			faultingObjectID = receivedObjects->faultingObjectID;
			faultingObjectType = receivedObjects->faultingObjectType;
		}
		if (success)
		{
			LOG_INFO("[WS]: Object pool successfully parsed.");
			set_object_pool_processing_state(ObjectPoolProcessingThreadState::Success);
		}
		else
		{
			LOG_ERROR("[WS]: Object pool failed to be parsed.");
			set_object_pool_processing_state(ObjectPoolProcessingThreadState::Fail);
		}
	}

	bool VirtualTerminalServerManagedWorkingSet::is_object_pool_transfer_in_progress() const
	{
		return iop_load_percentage() != 0.0f;
	}

} // namespace isobus
