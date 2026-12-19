//================================================================================================
/// @file isobus_virtual_terminal_server_auxiliary.cpp
///
/// @brief Auxiliary control (AUX-N) of the VT server, ISO 11783-6:2018 Annex J.
//================================================================================================
#include "isobus/isobus/can_general_parameter_group_numbers.hpp"
#include "isobus/isobus/can_message.hpp"
#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/isobus/can_stack_logger.hpp"
#include "isobus/isobus/isobus_virtual_terminal_server.hpp"
#include "isobus/utility/system_timing.hpp"

#include <algorithm>
#include <limits>

namespace isobus
{
	static constexpr std::uint32_t AUXILIARY_ANSWER_TIMEOUT_MS = 2000; ///< J.7.5, J.7.11
	static constexpr std::uint8_t AUXILIARY_MAXIMUM_ATTEMPTS = 3; ///< J.7.5, J.7.11
	static constexpr std::uint32_t AUXILIARY_MAINTENANCE_TIMEOUT_MS = 300; ///< J.7.10
	static constexpr std::uint32_t AUXILIARY_MAXIMUM_UPDATE_GAP_MS = 100; ///< A longer one means that we did not process the messages in time
	static constexpr std::uint8_t AUXILIARY_FUNCTION_TYPE_REMOVE = 0x1F; ///< J.7.5, not a type that can be assigned

	/// @brief The error codes of the Preferred Assignment response (J.7.8)
	enum PreferredAssignmentError : std::uint8_t
	{
		InputUnitNotValid = 0x01,
		FunctionObjectNotValid = 0x02,
		InputObjectNotValid = 0x04,
		DuplicateFunction = 0x08,
		AnyOtherPreferredAssignmentError = 0x10
	};

	static constexpr std::uint8_t get_low_byte(std::uint16_t value) noexcept
	{
		return static_cast<std::uint8_t>(value & 0xFFU);
	}

	static constexpr std::uint8_t get_high_byte(std::uint16_t value) noexcept
	{
		return static_cast<std::uint8_t>((value >> 8) & 0xFFU);
	}

	static std::uint16_t get_little_endian_uint16(const std::vector<std::uint8_t> &data, std::size_t index)
	{
		return static_cast<std::uint16_t>(data[index] | (static_cast<std::uint16_t>(data[index + 1]) << 8));
	}

	void VirtualTerminalServer::on_auxiliary_problem(AuxiliaryProblem problem, const AuxiliaryObjectReference &function, const AuxiliaryObjectReference &input)
	{
		LOG_WARNING("[VT Server]: Auxiliary problem %u, function %u, input %u", static_cast<unsigned>(problem), function.objectID, input.objectID);
	}

	void VirtualTerminalServer::on_auxiliary_assignments_changed()
	{
	}

	bool VirtualTerminalServer::get_is_auxiliary_assignment_allowed() const
	{
		return (nullptr != serverInternalControlFunction) && (0 == serverInternalControlFunction->get_NAME().get_function_instance());
	}

	std::shared_ptr<VirtualTerminalServerManagedWorkingSet> VirtualTerminalServer::get_auxiliary_working_set(std::uint64_t workingSetName) const
	{
		const auto workingSet = std::find_if(managedWorkingSetList.begin(), managedWorkingSetList.end(), [workingSetName](const auto &candidate) {
			return (!candidate->is_deletion_requested()) && candidate->get_is_object_pool_in_use() &&
			  (candidate->get_control_function()->get_NAME().get_full_name() == workingSetName);
		});
		return (managedWorkingSetList.end() == workingSet) ? nullptr : *workingSet;
	}

	std::shared_ptr<VTObject> VirtualTerminalServer::get_auxiliary_object(const AuxiliaryObjectReference &reference, VirtualTerminalObjectType type) const
	{
		const auto workingSet = get_auxiliary_working_set(reference.workingSetName);
		const auto object = (nullptr == workingSet) ? nullptr : workingSet->get_object_by_id(reference.objectID);
		return ((nullptr != object) && (type == object->get_object_type())) ? object : nullptr;
	}

	bool VirtualTerminalServer::get_is_auxiliary_input_unit_alive(std::uint64_t workingSetName) const
	{
		const auto workingSet = get_auxiliary_working_set(workingSetName);
		return (nullptr != workingSet) &&
		  !SystemTiming::time_expired_ms(workingSet->get_auxiliary_input_maintenance_timestamp_ms(), AUXILIARY_MAINTENANCE_TIMEOUT_MS);
	}

	bool VirtualTerminalServer::get_is_auxiliary_input_unit_ready(std::uint64_t workingSetName) const
	{
		return get_is_auxiliary_input_unit_alive(workingSetName) &&
		  (1 == get_auxiliary_working_set(workingSetName)->get_auxiliary_input_status());
	}

	std::vector<AuxiliaryFunctionState> VirtualTerminalServer::get_auxiliary_functions() const
	{
		std::vector<AuxiliaryFunctionState> functions;
		for (const auto &workingSet : managedWorkingSetList)
		{
			const auto name = workingSet->get_control_function()->get_NAME().get_full_name();
			if (nullptr == get_auxiliary_working_set(name))
			{
				continue;
			}
			for (const auto &object : workingSet->get_object_tree())
			{
				if ((nullptr == object.second) || (VirtualTerminalObjectType::AuxiliaryFunctionType2 != object.second->get_object_type()))
				{
					continue;
				}
				AuxiliaryFunctionState state;
				state.function = { name, object.first };
				state.preferredReceived = (0 != auxiliaryPreferredReceived.count(name));
				const auto record = auxiliaryFunctions.find(state.function);
				if (auxiliaryFunctions.end() != record)
				{
					state.preferred = record->second.preferred;
					state.requested = record->second.requested;
					state.assigned = record->second.assigned;
					state.problem = record->second.problem;
					state.inProgress = record->second.pending || record->second.waiting;
				}
				functions.push_back(state);
			}
		}
		return functions;
	}

	std::vector<AuxiliaryObjectReference> VirtualTerminalServer::get_auxiliary_inputs() const
	{
		std::vector<AuxiliaryObjectReference> inputs;
		for (const auto &workingSet : managedWorkingSetList)
		{
			const auto name = workingSet->get_control_function()->get_NAME().get_full_name();
			if (nullptr == get_auxiliary_working_set(name))
			{
				continue;
			}
			for (const auto &object : workingSet->get_object_tree())
			{
				if ((nullptr != object.second) && (VirtualTerminalObjectType::AuxiliaryInputType2 == object.second->get_object_type()))
				{
					inputs.push_back({ name, object.first });
				}
			}
		}
		return inputs;
	}

	std::vector<AuxiliaryObjectReference> VirtualTerminalServer::get_auxiliary_assignments_of(const AuxiliaryObjectReference &object) const
	{
		std::vector<AuxiliaryObjectReference> assignments;
		for (const auto &function : auxiliaryFunctions)
		{
			if (function.second.assigned.is_null())
			{
				continue;
			}
			if (function.first == object)
			{
				assignments.push_back(function.second.assigned);
			}
			else if (function.second.assigned == object)
			{
				assignments.push_back(function.first);
			}
		}
		return assignments;
	}

	AuxiliaryProblem VirtualTerminalServer::get_auxiliary_conflict(const AuxiliaryObjectReference &function,
	                                                               const AuxiliaryObjectReference &preferred,
	                                                               const AuxiliaryObjectReference &input,
	                                                               const std::vector<AuxiliaryObjectReference> &otherFunctions) const
	{
		const auto functionObject = std::static_pointer_cast<AuxiliaryFunctionType2>(get_auxiliary_object(function, VirtualTerminalObjectType::AuxiliaryFunctionType2));
		const auto inputObject = std::static_pointer_cast<AuxiliaryInputType2>(get_auxiliary_object(input, VirtualTerminalObjectType::AuxiliaryInputType2));

		if (nullptr == functionObject)
		{
			return AuxiliaryProblem::FunctionRemoved;
		}
		if (nullptr == inputObject)
		{
			return AuxiliaryProblem::InputRemoved;
		}
		if ((functionObject->get_function_type() != inputObject->get_function_type()) ||
		    (AUXILIARY_FUNCTION_TYPE_REMOVE == static_cast<std::uint8_t>(functionObject->get_function_type())))
		{
			return AuxiliaryProblem::TypeMismatch;
		}
		if (functionObject->get_function_attribute(AuxiliaryFunctionType2::FunctionAttribute::CriticalControl) &&
		    (!inputObject->get_function_attribute(AuxiliaryInputType2::FunctionAttribute::CriticalControl)))
		{
			return AuxiliaryProblem::CriticalControl;
		}
		if (functionObject->get_function_attribute(AuxiliaryFunctionType2::FunctionAttribute::AssignmentRestriction) && (preferred != input))
		{
			return AuxiliaryProblem::AssignmentRestricted;
		}
		if (!otherFunctions.empty())
		{
			if (inputObject->get_function_attribute(AuxiliaryInputType2::FunctionAttribute::SingleAssignment))
			{
				return AuxiliaryProblem::InputSingleAssignment;
			}
			const auto isSingle = [this](const AuxiliaryObjectReference &reference) {
				const auto object = get_auxiliary_object(reference, VirtualTerminalObjectType::AuxiliaryFunctionType2);
				return (nullptr != object) && std::static_pointer_cast<AuxiliaryFunctionType2>(object)->get_function_attribute(AuxiliaryFunctionType2::FunctionAttribute::SingleAssignment);
			};
			if (isSingle(function) || std::any_of(otherFunctions.begin(), otherFunctions.end(), isSingle))
			{
				return AuxiliaryProblem::FunctionSingleAssignment;
			}
		}
		return AuxiliaryProblem::None;
	}

	AuxiliaryProblem VirtualTerminalServer::get_auxiliary_assignment_problem(const AuxiliaryObjectReference &function, const AuxiliaryObjectReference &input) const
	{
		if (!get_is_auxiliary_assignment_allowed())
		{
			return AuxiliaryProblem::NotPrimaryTerminal;
		}
		const auto record = auxiliaryFunctions.find(function);
		if (auxiliaryFunctions.end() == record)
		{
			return (nullptr == get_auxiliary_object(function, VirtualTerminalObjectType::AuxiliaryFunctionType2)) ? AuxiliaryProblem::FunctionRemoved : AuxiliaryProblem::PreferredAssignmentMissing;
		}
		std::vector<AuxiliaryObjectReference> others;
		for (const auto &other : auxiliaryFunctions)
		{
			if ((other.first != function) && (!input.is_null()) && (other.second.requested == input))
			{
				others.push_back(other.first);
			}
		}
		const auto conflict = get_auxiliary_conflict(function, record->second.preferred, input, others);
		return ((AuxiliaryProblem::None == conflict) && (!get_is_auxiliary_input_unit_ready(input.workingSetName))) ? AuxiliaryProblem::InputNotReady : conflict;
	}

	AuxiliaryProblem VirtualTerminalServer::assign_auxiliary_input(const AuxiliaryObjectReference &function, const AuxiliaryObjectReference &input)
	{
		const auto record = auxiliaryFunctions.find(function);
		// J.1: the operator may always leave a function without input
		const auto problem = (input.is_null() && (auxiliaryFunctions.end() != record)) ? AuxiliaryProblem::None : get_auxiliary_assignment_problem(function, input);
		if (AuxiliaryProblem::None == problem)
		{
			request_auxiliary_input(record->second, input, true, true);
			run_auxiliary_assignment_process();
		}
		return problem;
	}

	void VirtualTerminalServer::process_auxiliary_input_maintenance(const CANMessage &message)
	{
		for (const auto &workingSet : managedWorkingSetList)
		{
			if (workingSet->contains_control_function(message.get_source_control_function()))
			{
				const auto &data = message.get_data();
				const auto name = workingSet->get_control_function()->get_NAME().get_full_name();
				const bool wasReady = get_is_auxiliary_input_unit_ready(name);
				workingSet->set_auxiliary_input_state(get_little_endian_uint16(data, 1), data[3], SystemTiming::get_timestamp_ms());
				if (wasReady != get_is_auxiliary_input_unit_ready(name))
				{
					on_auxiliary_objects_changed(); // J.5 1: its inputs can be used now, or they cannot any more
				}
			}
		}
	}

	void VirtualTerminalServer::process_preferred_auxiliary_assignment(const CANMessage &message, const std::shared_ptr<VirtualTerminalServerManagedWorkingSet> &workingSet)
	{
		const auto functionWorkingSetName = workingSet->get_control_function()->get_NAME().get_full_name();
		auto parsed = parse_preferred_auxiliary_assignment(message.get_data());
		const auto addError = [&parsed](PreferredAssignmentError error, std::uint16_t functionObjectID) {
			parsed.errorBitfield |= error;
			if (NULL_OBJECT_ID == parsed.faultingFunctionObjectID)
			{
				parsed.faultingFunctionObjectID = functionObjectID;
			}
		};

		if (!get_is_auxiliary_assignment_allowed())
		{
			// J.3.1: this VT neither assigns nor validates
			addError(AnyOtherPreferredAssignmentError, NULL_OBJECT_ID);
			parsed.assignments.clear();
		}
		for (const auto &assignment : parsed.assignments)
		{
			if (nullptr == get_auxiliary_object({ functionWorkingSetName, assignment.functionObjectID }, VirtualTerminalObjectType::AuxiliaryFunctionType2))
			{
				addError(FunctionObjectNotValid, assignment.functionObjectID);
			}
			const auto unit = std::find_if(managedWorkingSetList.begin(), managedWorkingSetList.end(), [&assignment](const auto &candidate) {
				return (!candidate->is_deletion_requested()) && (candidate->get_control_function()->get_NAME().get_full_name() == assignment.inputUnitName);
			});
			// J.7.7: the inputs of a unit that is not ready are what is not valid
			if ((managedWorkingSetList.end() == unit) ||
			    (get_is_auxiliary_input_unit_ready(assignment.inputUnitName) && ((*unit)->get_auxiliary_input_model_identification_code() != assignment.modelIdentificationCode)))
			{
				addError(InputUnitNotValid, assignment.functionObjectID);
			}
			else if ((!get_is_auxiliary_input_unit_ready(assignment.inputUnitName)) ||
			         (nullptr == get_auxiliary_object({ assignment.inputUnitName, assignment.inputObjectID }, VirtualTerminalObjectType::AuxiliaryInputType2)))
			{
				addError(InputObjectNotValid, assignment.functionObjectID);
			}
		}
		send_preferred_assignment_response(parsed.errorBitfield, parsed.faultingFunctionObjectID, message.get_source_control_function());
		if (0 != parsed.errorBitfield)
		{
			LOG_WARNING("[VT Server]: Client %u preferred assignment ignored, error %u, function %u", workingSet->get_control_function()->get_address(), parsed.errorBitfield, parsed.faultingFunctionObjectID);
			return;
		}

		// J.5 5: the message is the complete set of the functions of that working set
		auxiliaryPreferredReceived.insert(functionWorkingSetName);
		for (auto &function : auxiliaryFunctions)
		{
			if (function.first.workingSetName == functionWorkingSetName)
			{
				function.second.preferred = {};
			}
		}
		for (const auto &assignment : parsed.assignments)
		{
			auto &record = auxiliaryFunctions[{ functionWorkingSetName, assignment.functionObjectID }];
			record.preferred = { assignment.inputUnitName, assignment.inputObjectID };
			request_auxiliary_input(record, record.preferred, false, false);
		}
		for (auto &function : auxiliaryFunctions)
		{
			if ((function.first.workingSetName == functionWorkingSetName) && function.second.preferred.is_null())
			{
				request_auxiliary_input(function.second, {}, false, false);
			}
		}
		auxiliaryAssignmentsChanged = true;
		run_auxiliary_assignment_process();
	}

	void VirtualTerminalServer::request_auxiliary_input(AuxiliaryFunctionRecord &record, const AuxiliaryObjectReference &input, bool storeAsPreferred, bool repeat)
	{
		// J.5 8.II: what comes from a preferred assignment is not repeated
		if ((!repeat) && (record.requested == input) &&
		    (record.pending || record.waiting || (record.known && (record.assigned == input))))
		{
			return;
		}
		record.requested = input;
		record.problem = AuxiliaryProblem::None;
		record.storeAsPreferred = storeAsPreferred;
		record.sequence = ++auxiliarySequence;
		record.pending = true;
		if (record.waiting)
		{
			record.changed = true;
		}
		else
		{
			record.attempts = 0;
		}
		auxiliaryAssignmentsChanged = true;
	}

	void VirtualTerminalServer::reject_auxiliary_request(const AuxiliaryObjectReference &function, AuxiliaryFunctionRecord &record, AuxiliaryProblem problem)
	{
		on_auxiliary_problem(problem, function, record.requested);
		request_auxiliary_input(record, {}, false, true);
		record.problem = problem;
	}

	void VirtualTerminalServer::on_auxiliary_objects_changed()
	{
		auxiliaryAssignmentsChanged = true;
		run_auxiliary_assignment_process();
	}

	void VirtualTerminalServer::run_auxiliary_assignment_process()
	{
		if (!get_is_auxiliary_assignment_allowed())
		{
			return;
		}

		for (auto function = auxiliaryFunctions.begin(); auxiliaryFunctions.end() != function;)
		{
			if (nullptr != get_auxiliary_object(function->first, VirtualTerminalObjectType::AuxiliaryFunctionType2))
			{
				++function;
				continue;
			}
			const auto input = function->second.requested.is_null() ? function->second.assigned : function->second.requested;
			if (!input.is_null())
			{
				on_auxiliary_problem(AuxiliaryProblem::FunctionRemoved, function->first, input);
			}
			function = auxiliaryFunctions.erase(function);
		}
		for (auto input = auxiliaryInputs.begin(); auxiliaryInputs.end() != input;)
		{
			input = (nullptr == get_auxiliary_object(input->first, VirtualTerminalObjectType::AuxiliaryInputType2)) ? auxiliaryInputs.erase(input) : std::next(input);
		}

		// J.5 1 to 4. A new function is commanded to have no input (9) and a new input is disabled (10).
		for (const auto &workingSet : managedWorkingSetList)
		{
			const auto name = workingSet->get_control_function()->get_NAME().get_full_name();
			const bool takeFunctions = (nullptr != get_auxiliary_working_set(name)) && (0 != auxiliaryPreferredReceived.count(name));
			const bool takeInputs = get_is_auxiliary_input_unit_ready(name);
			if ((!takeFunctions) && (!takeInputs))
			{
				continue;
			}
			for (const auto &object : workingSet->get_object_tree())
			{
				if (nullptr == object.second)
				{
					continue;
				}
				if (takeFunctions && (VirtualTerminalObjectType::AuxiliaryFunctionType2 == object.second->get_object_type()))
				{
					const auto inserted = auxiliaryFunctions.emplace(AuxiliaryObjectReference{ name, object.first }, AuxiliaryFunctionRecord());
					if (inserted.second)
					{
						request_auxiliary_input(inserted.first->second, {}, false, true);
					}
				}
				else if (takeInputs && (VirtualTerminalObjectType::AuxiliaryInputType2 == object.second->get_object_type()))
				{
					auxiliaryInputs.emplace(AuxiliaryObjectReference{ name, object.first }, AuxiliaryInputRecord());
				}
			}
		}

		// J.5 6: in the order of the requests, so the assignment that was there first stays
		std::vector<std::pair<const AuxiliaryObjectReference, AuxiliaryFunctionRecord> *> requests;
		for (auto &function : auxiliaryFunctions)
		{
			if (!function.second.requested.is_null())
			{
				requests.push_back(&function);
			}
		}
		std::sort(requests.begin(), requests.end(), [](const auto *first, const auto *second) { return first->second.sequence < second->second.sequence; });
		std::map<AuxiliaryObjectReference, std::vector<AuxiliaryObjectReference>> accepted;
		for (auto *request : requests)
		{
			auto &functionsOfInput = accepted[request->second.requested];
			const auto conflict = get_auxiliary_conflict(request->first, request->second.preferred, request->second.requested, functionsOfInput);
			if (AuxiliaryProblem::None == conflict)
			{
				functionsOfInput.push_back(request->first);
			}
			else
			{
				reject_auxiliary_request(request->first, request->second, conflict); // J.5 7
			}
		}
	}

	void VirtualTerminalServer::lose_auxiliary_input_unit(std::uint64_t workingSetName)
	{
		for (auto &function : auxiliaryFunctions)
		{
			if ((!function.second.requested.is_null()) && (function.second.requested.workingSetName == workingSetName))
			{
				reject_auxiliary_request(function.first, function.second, AuxiliaryProblem::InputUnitLost);
			}
		}
		for (auto input = auxiliaryInputs.begin(); auxiliaryInputs.end() != input;)
		{
			input = (input->first.workingSetName == workingSetName) ? auxiliaryInputs.erase(input) : std::next(input);
		}
		auxiliaryAssignmentsChanged = true;
	}

	void VirtualTerminalServer::suspend_auxiliary_assignments_for_working_set(std::uint64_t workingSetName)
	{
		for (auto function = auxiliaryFunctions.begin(); auxiliaryFunctions.end() != function;)
		{
			if (function->first.workingSetName != workingSetName)
			{
				++function;
				continue;
			}
			const auto input = function->second.requested.is_null() ? function->second.assigned : function->second.requested;
			if (!input.is_null())
			{
				on_auxiliary_problem(AuxiliaryProblem::FunctionRemoved, function->first, input);
			}
			function = auxiliaryFunctions.erase(function);
		}
		auxiliaryPreferredReceived.erase(workingSetName);
		lose_auxiliary_input_unit(workingSetName);
	}

	void VirtualTerminalServer::process_auxiliary_assignment_response(const std::vector<std::uint8_t> &data, std::uint64_t workingSetName)
	{
		const auto function = auxiliaryFunctions.find({ workingSetName, get_little_endian_uint16(data, 1) });
		if ((auxiliaryFunctions.end() == function) || (!function->second.waiting))
		{
			return;
		}
		auto &record = function->second;
		const bool requestChanged = record.changed;
		record.waiting = false;
		record.changed = false;
		record.known = true;
		record.attempts = 0;
		auxiliaryAssignmentsChanged = true;

		if (0 == (data[3] & 0x01)) // Bit 1 is not an error (J.7.6 a)
		{
			record.assigned = record.sent;
			return;
		}
		const auto previous = record.assigned;
		if (record.sent.is_null())
		{
			record.assigned = {};
			// Some working sets do not accept to remove what is not there
			if (!previous.is_null())
			{
				on_auxiliary_problem(AuxiliaryProblem::FunctionRejected, function->first, {});
			}
			return;
		}
		on_auxiliary_problem(AuxiliaryProblem::FunctionRejected, function->first, record.sent);
		if (!requestChanged)
		{
			// What it had is not what was asked for any more
			request_auxiliary_input(record, {}, false, true);
			record.problem = AuxiliaryProblem::FunctionRejected;
			record.pending = !previous.is_null();
		}
	}

	void VirtualTerminalServer::process_auxiliary_input_enable_response(const std::vector<std::uint8_t> &data, std::uint64_t workingSetName)
	{
		const auto input = auxiliaryInputs.find({ workingSetName, get_little_endian_uint16(data, 1) });
		if ((auxiliaryInputs.end() == input) || (!input->second.waiting))
		{
			return;
		}
		if (0 != data[4])
		{
			fail_auxiliary_input(input->first, input->second, AuxiliaryProblem::InputRejected);
		}
		else if (input->second.sentEnable == (0 != data[3])) // If not, it answers an earlier command
		{
			input->second.waiting = false;
			input->second.attempts = 0;
			input->second.state = input->second.sentEnable ? AuxiliaryInputRecord::State::Enabled : AuxiliaryInputRecord::State::Disabled;
			auxiliaryAssignmentsChanged = true;
		}
	}

	void VirtualTerminalServer::fail_auxiliary_input(const AuxiliaryObjectReference &input, AuxiliaryInputRecord &record, AuxiliaryProblem problem)
	{
		bool reported = false;
		record.waiting = false;
		record.attempts = 0;
		record.state = AuxiliaryInputRecord::State::Disabled; // Not tried again until a function asks for it
		for (auto &function : auxiliaryFunctions)
		{
			auto &request = function.second;
			if (request.requested != input)
			{
				continue;
			}
			reported = true;
			if (request.storeAsPreferred && request.known && (!request.waiting) && (!request.assigned.is_null()) && (request.assigned != input))
			{
				on_auxiliary_problem(problem, function.first, input);
				request.problem = problem;
				request.requested = request.assigned; // Nothing was commanded to the function: it keeps what it had
				request.pending = false;
			}
			else
			{
				reject_auxiliary_request(function.first, request, problem);
			}
		}
		if (!reported)
		{
			on_auxiliary_problem(problem, {}, input);
		}
		if (AuxiliaryProblem::InputNotResponding == problem)
		{
			// The unit does not answer: the inputs that nobody asked for are not worth an alert each
			for (auto &other : auxiliaryInputs)
			{
				if ((other.first.workingSetName == input.workingSetName) && (AuxiliaryInputRecord::State::Unknown == other.second.state) &&
				    std::none_of(auxiliaryFunctions.begin(), auxiliaryFunctions.end(), [&other](const auto &function) { return function.second.requested == other.first; }))
				{
					other.second.state = AuxiliaryInputRecord::State::Disabled;
				}
			}
		}
		auxiliaryAssignmentsChanged = true;
	}

	void VirtualTerminalServer::fail_auxiliary_function(const AuxiliaryObjectReference &function, AuxiliaryFunctionRecord &record, AuxiliaryProblem problem)
	{
		on_auxiliary_problem(problem, function, record.sent.is_null() ? record.assigned : record.sent);
		record.problem = problem;
		record.attempts = 0;
		record.known = false;
		record.pending = false;
		record.requested = {};
		record.assigned = {};
		for (auto &other : auxiliaryFunctions)
		{
			// Its working set does not answer: the functions that had nothing are not worth an alert each
			if ((other.first.workingSetName == function.workingSetName) && other.second.requested.is_null() && other.second.assigned.is_null())
			{
				other.second.pending = false;
			}
		}
		auxiliaryAssignmentsChanged = true;
	}

	void VirtualTerminalServer::update_auxiliary_assignments()
	{
		// J.7.10. If we were late, the maintenance messages are still waiting to be processed.
		if (SystemTiming::time_expired_ms(auxiliaryUpdateTimestamp_ms, AUXILIARY_MAXIMUM_UPDATE_GAP_MS))
		{
			auxiliaryWatchTimestamp_ms = SystemTiming::get_timestamp_ms();
		}
		auxiliaryUpdateTimestamp_ms = SystemTiming::get_timestamp_ms();
		if (SystemTiming::time_expired_ms(auxiliaryWatchTimestamp_ms, AUXILIARY_MAINTENANCE_TIMEOUT_MS))
		{
			std::set<std::uint64_t> units;
			for (const auto &input : auxiliaryInputs)
			{
				units.insert(input.first.workingSetName);
			}
			for (const auto &function : auxiliaryFunctions)
			{
				if (!function.second.requested.is_null())
				{
					units.insert(function.second.requested.workingSetName);
				}
			}
			for (const auto unit : units)
			{
				if (!get_is_auxiliary_input_unit_alive(unit))
				{
					lose_auxiliary_input_unit(unit);
				}
			}
		}

		send_auxiliary_input_commands();
		send_auxiliary_function_commands();
		if (auxiliaryAssignmentsChanged)
		{
			auxiliaryAssignmentsChanged = false;
			on_auxiliary_assignments_changed();
		}
	}

	void VirtualTerminalServer::send_auxiliary_input_commands()
	{
		std::set<std::uint64_t> waitingUnits; // One command at a time to each unit
		for (auto &input : auxiliaryInputs)
		{
			auto &record = input.second;
			if (!record.waiting)
			{
				continue;
			}
			if (!SystemTiming::time_expired_ms(record.timestamp_ms, AUXILIARY_ANSWER_TIMEOUT_MS))
			{
				waitingUnits.insert(input.first.workingSetName);
			}
			else if (record.attempts >= AUXILIARY_MAXIMUM_ATTEMPTS)
			{
				fail_auxiliary_input(input.first, record, AuxiliaryProblem::InputNotResponding);
			}
			else
			{
				record.waiting = false;
			}
		}

		for (const bool enable : { true, false })
		{
			for (auto &input : auxiliaryInputs)
			{
				auto &record = input.second;
				const bool requested = std::any_of(auxiliaryFunctions.begin(), auxiliaryFunctions.end(), [&input](const auto &function) {
					return function.second.requested == input.first;
				});
				// J.6 9: it is disabled after the functions that had it left it
				const bool inUse = std::any_of(auxiliaryFunctions.begin(), auxiliaryFunctions.end(), [&input](const auto &function) {
					return (function.second.assigned == input.first) || (function.second.waiting && (function.second.sent == input.first));
				});
				if (record.waiting || (requested != enable) || ((!enable) && inUse) ||
				    (record.state == (enable ? AuxiliaryInputRecord::State::Enabled : AuxiliaryInputRecord::State::Disabled)) ||
				    (0 != waitingUnits.count(input.first.workingSetName)) ||
				    (!get_is_auxiliary_input_unit_ready(input.first.workingSetName)))
				{
					continue;
				}
				if (send_auxiliary_input_enable_command(input.first.objectID, enable, get_auxiliary_working_set(input.first.workingSetName)->get_control_function()))
				{
					record.attempts = (record.sentEnable == enable) ? static_cast<std::uint8_t>(record.attempts + 1) : 1;
					record.sentEnable = enable;
					record.waiting = true;
					record.timestamp_ms = SystemTiming::get_timestamp_ms();
					waitingUnits.insert(input.first.workingSetName);
				}
			}
		}
	}

	void VirtualTerminalServer::send_auxiliary_function_commands()
	{
		std::set<std::uint64_t> waitingWorkingSets; // J.7.5: one command at a time to each working set
		for (auto &function : auxiliaryFunctions)
		{
			auto &record = function.second;
			if (!record.waiting)
			{
				continue;
			}
			if (!SystemTiming::time_expired_ms(record.timestamp_ms, AUXILIARY_ANSWER_TIMEOUT_MS))
			{
				waitingWorkingSets.insert(function.first.workingSetName);
				continue;
			}
			record.waiting = false;
			if (record.changed)
			{
				record.changed = false;
				record.known = false;
				record.attempts = 0;
			}
			else if (record.attempts >= AUXILIARY_MAXIMUM_ATTEMPTS)
			{
				fail_auxiliary_function(function.first, record, AuxiliaryProblem::FunctionNotResponding);
			}
			else
			{
				record.pending = true;
			}
		}

		const auto isSingle = [this](const AuxiliaryObjectReference &function, const AuxiliaryObjectReference &input) {
			const auto functionObject = get_auxiliary_object(function, VirtualTerminalObjectType::AuxiliaryFunctionType2);
			const auto inputObject = get_auxiliary_object(input, VirtualTerminalObjectType::AuxiliaryInputType2);
			return ((nullptr != functionObject) && std::static_pointer_cast<AuxiliaryFunctionType2>(functionObject)->get_function_attribute(AuxiliaryFunctionType2::FunctionAttribute::SingleAssignment)) ||
			  ((nullptr != inputObject) && std::static_pointer_cast<AuxiliaryInputType2>(inputObject)->get_function_attribute(AuxiliaryInputType2::FunctionAttribute::SingleAssignment));
		};

		// First what loses its input, then what gets one and last what never had one
		for (int turn = 0; turn < 3; ++turn)
		{
			for (auto &function : auxiliaryFunctions)
			{
				auto &record = function.second;
				const int turnOfRecord = (!record.requested.is_null()) ? 1 : ((!record.assigned.is_null()) ? 0 : 2);
				if ((!record.pending) || (turn != turnOfRecord) || (0 != waitingWorkingSets.count(function.first.workingSetName)))
				{
					continue;
				}
				const auto workingSet = get_auxiliary_working_set(function.first.workingSetName);
				const auto functionObject = get_auxiliary_object(function.first, VirtualTerminalObjectType::AuxiliaryFunctionType2);
				if ((nullptr == workingSet) || (nullptr == functionObject))
				{
					continue;
				}

				auto target = record.requested;
				if (!target.is_null())
				{
					const auto input = auxiliaryInputs.find(target);
					if ((auxiliaryInputs.end() == input) || input->second.waiting || (AuxiliaryInputRecord::State::Enabled != input->second.state))
					{
						continue; // J.5 8, J.7.11: the input is enabled first
					}
					// A function that does not share its input waits until the previous one left it
					const bool occupied = std::any_of(auxiliaryFunctions.begin(), auxiliaryFunctions.end(), [&](const auto &other) {
						return (other.first != function.first) && (other.second.requested != target) &&
						  ((other.second.assigned == target) || (other.second.waiting && (other.second.sent == target))) &&
						  (isSingle(function.first, target) || isSingle(other.first, target));
					});
					if (occupied)
					{
						if (record.assigned.is_null())
						{
							continue;
						}
						target = {}; // It leaves its own, the other function may be waiting for it
					}
				}

				PreferredAuxiliaryAssignment assignment;
				assignment.inputUnitName = target.workingSetName;
				assignment.inputObjectID = target.objectID;
				assignment.functionObjectID = function.first.objectID;
				assignment.functionType = static_cast<std::uint8_t>(std::static_pointer_cast<AuxiliaryFunctionType2>(functionObject)->get_function_type());
				const bool complete = (target == record.requested);
				if (send_auxiliary_assignment_command(assignment, workingSet->get_control_function(), target.is_null(), complete && record.storeAsPreferred))
				{
					record.sent = target;
					record.pending = !complete;
					record.waiting = true;
					record.changed = false;
					++record.attempts;
					record.timestamp_ms = SystemTiming::get_timestamp_ms();
					waitingWorkingSets.insert(function.first.workingSetName);
					auxiliaryAssignmentsChanged = true;
				}
			}
		}
	}

	bool VirtualTerminalServer::send_auxiliary_capabilities_response(std::uint8_t requestType, std::shared_ptr<ControlFunction> destination) const
	{
		std::vector<AuxiliaryCapabilitiesUnit> units;
		if (requestType <= 1)
		{
			const auto requestedType = (0 == requestType)
			  ? VirtualTerminalObjectType::AuxiliaryInputType2
			  : VirtualTerminalObjectType::AuxiliaryFunctionType2;
			for (const auto &workingSet : managedWorkingSetList)
			{
				if (nullptr == workingSet->get_working_set_object())
					continue;
				std::map<std::uint16_t, std::uint8_t> groupedSets;
				const auto workingSetName = workingSet->get_control_function()->get_NAME().get_full_name();
				for (const auto &entry : workingSet->get_object_tree())
				{
					if ((nullptr == entry.second) || (requestedType != entry.second->get_object_type()))
						continue;
					std::uint32_t attributes = 0;
					if (entry.second->get_attribute(2, attributes))
					{
						const bool assigned = !get_auxiliary_assignments_of({ workingSetName, entry.first }).empty();
						const std::uint8_t assignedAttributes = static_cast<std::uint8_t>(requestType | (assigned ? 0x02 : 0));
						const std::uint16_t key = static_cast<std::uint8_t>(attributes) |
						                          (static_cast<std::uint16_t>(assignedAttributes) << 8);
						auto &count = groupedSets[key];
						if (count < 0xFF)
							++count;
					}
				}
				if (groupedSets.empty() || (units.size() == 0xFF))
					continue;
				AuxiliaryCapabilitiesUnit unit;
				unit.name = workingSetName;
				for (const auto &set : groupedSets)
					unit.sets.push_back({ set.second, static_cast<std::uint8_t>(set.first), static_cast<std::uint8_t>(set.first >> 8) });
				units.push_back(std::move(unit));
			}
		}
		auto buffer = make_auxiliary_capabilities_response(requestType, units);
		// 4.6.26: the answer without units is shorter than a frame
		buffer.resize(std::max<std::size_t>(buffer.size(), CAN_DATA_LENGTH), 0xFF);
		return CANNetworkManager::CANNetwork.send_can_message(
		  static_cast<std::uint32_t>(CANLibParameterGroupNumber::VirtualTerminalToECU),
		  buffer.data(), buffer.size(), serverInternalControlFunction, destination, get_priority());
	}

	bool VirtualTerminalServer::send_preferred_assignment_response(
	  std::uint8_t errorBitfield, std::uint16_t faultingFunctionObjectID,
	  std::shared_ptr<ControlFunction> destination) const
	{
		const auto buffer = make_preferred_assignment_response(errorBitfield,
		                                                       faultingFunctionObjectID);
		return CANNetworkManager::CANNetwork.send_can_message(
		  static_cast<std::uint32_t>(CANLibParameterGroupNumber::VirtualTerminalToECU),
		  buffer.data(), buffer.size(), serverInternalControlFunction, destination, get_priority());
	}

	bool VirtualTerminalServer::send_auxiliary_input_enable_command(
	  std::uint16_t inputObjectID, bool enable, std::shared_ptr<ControlFunction> destination) const
	{
		const auto buffer = make_auxiliary_input_enable_command(inputObjectID, enable);
		return CANNetworkManager::CANNetwork.send_can_message(
		  static_cast<std::uint32_t>(CANLibParameterGroupNumber::VirtualTerminalToECU),
		  buffer.data(), buffer.size(), serverInternalControlFunction, destination, get_priority());
	}

	bool VirtualTerminalServer::send_auxiliary_assignment_command(
	  const PreferredAuxiliaryAssignment &assignment,
	  std::shared_ptr<ControlFunction> destination, bool remove, bool storeAsPreferred) const
	{
		const auto buffer = make_auxiliary_assignment_command(assignment, remove, storeAsPreferred);
		return CANNetworkManager::CANNetwork.send_can_message(
		  static_cast<std::uint32_t>(CANLibParameterGroupNumber::VirtualTerminalToECU),
		  buffer.data(), buffer.size(), serverInternalControlFunction, destination, get_priority());
	}

	std::array<std::uint8_t, CAN_DATA_LENGTH> VirtualTerminalServer::make_preferred_assignment_response(
	  std::uint8_t errorBitfield, std::uint16_t faultingFunctionObjectID)
	{
		return {
		  static_cast<std::uint8_t>(Function::PreferredAssignmentCommand),
		  errorBitfield,
		  get_low_byte(faultingFunctionObjectID),
		  get_high_byte(faultingFunctionObjectID),
		  0xFF, 0xFF, 0xFF, 0xFF
		};
	}

	std::array<std::uint8_t, CAN_DATA_LENGTH> VirtualTerminalServer::make_auxiliary_input_enable_command(
	  std::uint16_t inputObjectID, bool enable)
	{
		return {
		  static_cast<std::uint8_t>(Function::AuxiliaryInputStatusTypeTwoEnableCommand),
		  get_low_byte(inputObjectID), get_high_byte(inputObjectID),
		  static_cast<std::uint8_t>(enable), 0xFF, 0xFF, 0xFF, 0xFF
		};
	}

	std::array<std::uint8_t, 14> VirtualTerminalServer::make_auxiliary_assignment_command(
	  const PreferredAuxiliaryAssignment &assignment, bool remove, bool storeAsPreferred)
	{
		std::array<std::uint8_t, 14> buffer{};
		buffer[0] = static_cast<std::uint8_t>(Function::AuxiliaryAssignmentTypeTwoCommand);
		const auto inputName = remove ? std::numeric_limits<std::uint64_t>::max() : assignment.inputUnitName;
		for (std::uint8_t byte = 0; byte < 8; ++byte)
			buffer[1 + byte] = static_cast<std::uint8_t>(inputName >> (8 * byte));
		// Bit 7: 1 = do not store as preferred. Only what the operator does is stored.
		buffer[9] = static_cast<std::uint8_t>((storeAsPreferred ? 0x00 : 0x80) | (remove ? 0x1F : assignment.functionType));
		const auto inputObjectID = remove ? NULL_OBJECT_ID : assignment.inputObjectID;
		buffer[10] = get_low_byte(inputObjectID);
		buffer[11] = get_high_byte(inputObjectID);
		buffer[12] = get_low_byte(assignment.functionObjectID);
		buffer[13] = get_high_byte(assignment.functionObjectID);
		return buffer;
	}

	std::vector<std::uint8_t> VirtualTerminalServer::make_auxiliary_capabilities_response(
	  std::uint8_t requestType, const std::vector<AuxiliaryCapabilitiesUnit> &units)
	{
		std::vector<std::uint8_t> buffer = {
		  static_cast<std::uint8_t>(Function::AuxiliaryCapabilitiesRequest), 0
		};
		if (requestType > 1)
			return buffer;
		buffer[1] = static_cast<std::uint8_t>(std::min<std::size_t>(units.size(), 0xFF));
		for (std::size_t index = 0; index < buffer[1]; ++index)
		{
			const auto &unit = units[index];
			for (std::uint8_t byte = 0; byte < 8; ++byte)
				buffer.push_back(static_cast<std::uint8_t>(unit.name >> (8 * byte)));
			buffer.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(unit.sets.size(), 0xFF)));
			std::size_t setIndex = 0;
			for (const auto &set : unit.sets)
			{
				if (setIndex++ == 0xFF)
					break;
				buffer.push_back(set.numberOfInstances);
				buffer.push_back(set.functionAttributes);
				buffer.push_back(set.assignedAttributes);
			}
		}
		return buffer;
	}

	VirtualTerminalServer::PreferredAuxiliaryAssignmentParseResult
	VirtualTerminalServer::parse_preferred_auxiliary_assignment(const std::vector<std::uint8_t> &messageData)
	{
		PreferredAuxiliaryAssignmentParseResult result;
		if ((messageData.size() < 2) ||
		    (messageData[0] != static_cast<std::uint8_t>(Function::PreferredAssignmentCommand)))
		{
			result.errorBitfield = 0x10;
			return result;
		}

		std::size_t offset = 2;
		std::set<std::uint16_t> functionIDs;
		for (std::uint16_t unitIndex = 0; unitIndex < messageData[1]; ++unitIndex)
		{
			if ((offset + 11) > messageData.size())
			{
				result.errorBitfield |= 0x10;
				return result;
			}
			std::uint64_t inputName = 0;
			for (std::uint8_t byte = 0; byte < 8; ++byte)
				inputName |= static_cast<std::uint64_t>(messageData[offset + byte]) << (8 * byte);
			offset += 8;
			const auto model = static_cast<std::uint16_t>(messageData[offset]) |
			                   (static_cast<std::uint16_t>(messageData[offset + 1]) << 8);
			offset += 2;
			const auto numberOfFunctions = messageData[offset++];
			if ((offset + (static_cast<std::size_t>(numberOfFunctions) * 4)) > messageData.size())
			{
				result.errorBitfield |= 0x10;
				return result;
			}
			for (std::uint16_t functionIndex = 0; functionIndex < numberOfFunctions; ++functionIndex)
			{
				PreferredAuxiliaryAssignment assignment;
				assignment.inputUnitName = inputName;
				assignment.modelIdentificationCode = model;
				assignment.functionObjectID = static_cast<std::uint16_t>(messageData[offset]) |
				                              (static_cast<std::uint16_t>(messageData[offset + 1]) << 8);
				assignment.inputObjectID = static_cast<std::uint16_t>(messageData[offset + 2]) |
				                           (static_cast<std::uint16_t>(messageData[offset + 3]) << 8);
				offset += 4;
				if (!functionIDs.insert(assignment.functionObjectID).second)
				{
					result.errorBitfield |= 0x08;
					if (NULL_OBJECT_ID == result.faultingFunctionObjectID)
						result.faultingFunctionObjectID = assignment.functionObjectID;
				}
				result.assignments.push_back(assignment);
			}
		}

		for (; offset < messageData.size(); ++offset)
		{
			if (0xFF != messageData[offset])
			{
				result.errorBitfield |= 0x10;
				break;
			}
		}
		return result;
	}
}
