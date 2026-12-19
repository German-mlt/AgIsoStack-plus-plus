//================================================================================================
/// @file isobus_virtual_terminal_auxiliary.hpp
///
/// @brief Types of the auxiliary control (AUX-N) of the VT server, ISO 11783-6 Annex J.
//================================================================================================
#ifndef ISOBUS_VIRTUAL_TERMINAL_AUXILIARY_HPP
#define ISOBUS_VIRTUAL_TERMINAL_AUXILIARY_HPP

#include "isobus/isobus/isobus_virtual_terminal_base.hpp"
#include "isobus/isobus/isobus_virtual_terminal_objects.hpp"

#include <cstdint>
#include <tuple>

namespace isobus
{
	/// @brief An auxiliary function or input of the network: its working set and its object ID
	struct AuxiliaryObjectReference
	{
		std::uint64_t workingSetName = 0; ///< The NAME of the working set master
		std::uint16_t objectID = NULL_OBJECT_ID; ///< The object in the pool of that working set

		/// @brief Tells if it references nothing
		/// @returns true if it references nothing
		bool is_null() const
		{
			return NULL_OBJECT_ID == objectID;
		}

		/// @brief Equality
		/// @param[in] other The reference to compare with
		/// @returns true if both are the same object
		bool operator==(const AuxiliaryObjectReference &other) const
		{
			return (objectID == other.objectID) && (is_null() || (workingSetName == other.workingSetName));
		}

		/// @brief Inequality
		/// @param[in] other The reference to compare with
		/// @returns true if they are different objects
		bool operator!=(const AuxiliaryObjectReference &other) const
		{
			return !(*this == other);
		}

		/// @brief Order, to use it as a key
		/// @param[in] other The reference to compare with
		/// @returns true if this one goes first
		bool operator<(const AuxiliaryObjectReference &other) const
		{
			return std::tie(workingSetName, objectID) < std::tie(other.workingSetName, other.objectID);
		}
	};

	/// @brief Why an auxiliary assignment is not possible, was removed or failed
	enum class AuxiliaryProblem : std::uint8_t
	{
		None,
		NotPrimaryTerminal, ///< J.3.1: only the VT with function instance 0 assigns
		PreferredAssignmentMissing, ///< J.6 1: the working set of the function did not send its preferred assignment yet
		InputNotReady, ///< J.7.10: the input unit is not ready
		TypeMismatch, ///< J.5 6.I
		FunctionSingleAssignment, ///< J.5 6.II: a function on that input does not share it
		InputSingleAssignment, ///< J.5 6.III: the input admits only one function
		AssignmentRestricted, ///< J.5 6.IV: the function admits only its preferred input
		CriticalControl, ///< J.5 6.V: a critical function on an input that is not
		InputRemoved, ///< J.5 6.VII: the input is gone
		FunctionRemoved, ///< J.5 6.VII: the function is gone
		InputUnitLost, ///< J.7.10: no maintenance message from the input unit
		FunctionRejected, ///< J.7.6: the working set of the function did not accept the assignment
		FunctionNotResponding, ///< J.7.5: three attempts without an answer
		InputRejected, ///< J.7.12: the input unit did not accept to enable or disable the input
		InputNotResponding ///< J.7.11: three attempts without an answer
	};

	/// @brief The assignment of an auxiliary function
	struct AuxiliaryFunctionState
	{
		AuxiliaryObjectReference function; ///< The function
		AuxiliaryObjectReference preferred; ///< Its input in the last preferred assignment, the only one that a restricted function admits
		AuxiliaryObjectReference requested; ///< The input that it has to have
		AuxiliaryObjectReference assigned; ///< The input that its working set accepted
		AuxiliaryProblem problem = AuxiliaryProblem::None; ///< What happened to the last request
		bool inProgress = false; ///< A command is due or waits for its answer
		bool preferredReceived = false; ///< Its working set sent a valid preferred assignment
	};
} // namespace isobus

#endif // ISOBUS_VIRTUAL_TERMINAL_AUXILIARY_HPP
