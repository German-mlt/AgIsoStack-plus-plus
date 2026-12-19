//================================================================================================
/// @file isobus_virtual_terminal_working_set_base.hpp
///
/// @brief A base class for a VT working set that isolates common working set functionality
/// so that things useful to VT designer application and a VT server application can be shared.
/// @author Adrian Del Grosso
///
/// @copyright 2024 The Open-Agriculture Developers
//================================================================================================
#ifndef ISOBUS_VIRTUAL_TERMINAL_WORKING_SET_BASE_HPP
#define ISOBUS_VIRTUAL_TERMINAL_WORKING_SET_BASE_HPP

#include "isobus/isobus/isobus_virtual_terminal_objects.hpp"

#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace isobus
{
	/// @brief A base class for a VT working set that isolates common working set functionality
	/// so that things useful to VT designer application and a VT server application can be shared.
	class VirtualTerminalWorkingSetBase
	{
	public:
		/// @brief How the parser treats an invalid value inside an object whose length is known
		enum class ParsePolicy : std::uint8_t
		{
			Strict, ///< Reject the object pool (default)
			Tolerant ///< Substitute a safe value or leave the object undrawable, record a ParseIssue and keep parsing
		};

		/// @brief Something the tolerant parser accepted instead of rejecting the object pool
		struct ParseIssue
		{
			std::uint16_t objectID; ///< The object that carried the invalid value
			std::uint8_t objectType; ///< Its object type
			std::string description; ///< What was invalid and what the parser did instead
		};

		/// @brief Selects how invalid values are treated. Truncated data, unknown object types,
		/// more than one Working Set object and invalid auxiliary control objects are always rejected.
		/// @param[in] policy The parse policy to use from the next parsed object on
		void set_parse_policy(ParsePolicy policy);

		/// @brief Returns the parse policy
		/// @returns The parse policy
		ParsePolicy get_parse_policy() const;

		/// @brief Returns what the tolerant parser accepted since the last clear_parse_issues()
		/// @returns The accepted issues, in parse order
		std::vector<ParseIssue> get_parse_issues() const;

		/// @brief Forgets the recorded parse issues, for example before parsing a new object pool
		void clear_parse_issues();

		/// @brief Takes a raw block of IOP data and parses it into VT objects
		/// @param[in] iopData A pointer to the raw IOP data
		/// @param[in] iopLength The length of the raw IOP data
		/// @returns true if the IOP data was parsed successfully, otherwise false
		bool parse_iop_into_objects(std::uint8_t *iopData, std::uint32_t iopLength);

		/// @brief Returns a colour from this working set's current colour table, by index
		/// @param[in] colourIndex The index into the VT's colour table to retrieve
		/// @returns A colour from this working set's current colour table, by index
		VTColourVector get_colour(std::uint8_t colourIndex) const;
		bool select_colour_map(std::uint16_t objectID);
		std::uint16_t get_selected_colour_map() const;
		bool select_colour_palette(std::uint16_t objectID);
		std::uint16_t get_selected_colour_palette() const;
		void reset_external_objects();

		/// @brief Returns the working set's object tree
		/// @returns The working set's object tree
		const std::map<std::uint16_t, std::shared_ptr<VTObject>> &get_object_tree() const;

		/// @brief Returns a VT object from the object tree by object ID
		/// @param[in] objectID The object ID to retrieve from the object tree
		/// @returns A VT object from the object tree by object ID, or an empty shared pointer if not found
		std::shared_ptr<VTObject> get_object_by_id(std::uint16_t objectID);

		/// @brief Returns the working set object in the object pool, if one exists
		/// @returns The working set object in the object pool, if one exists, otherwise an empty shared pointer
		std::shared_ptr<VTObject> get_working_set_object();

		/// @brief Returns the languages that the working set supports (ISO 11783-6 4.6.5)
		/// @details They come from the Working Set object, or from the Working Set Special Controls
		/// object, which replaces that list, if the object pool has one with languages.
		/// @returns ISO 639-1 codes such as "en", with the ISO 3166-1 code of the country if it is known: "en-GB"
		std::vector<std::string> get_supported_languages();

		/// @brief Appends raw IOP data to the working set's IOP file data
		/// @param[in] dataToAdd The raw IOP data to add to the working set
		void add_iop_raw_data(const std::vector<std::uint8_t> &dataToAdd);

		/// @brief Returns the number of discrete IOP file chunks that have been added to the object pool
		/// @returns The number of discrete IOP file chunks that have been added to the object pool
		std::size_t get_number_iop_files() const;

		/// @brief Returns the bytes of raw IOP data that this working set holds, parsed or not
		/// @returns The bytes of raw IOP data that this working set holds, parsed or not
		std::uint64_t get_iop_raw_data_size() const;

		/// @brief Returns IOP file data by index of IOP file
		/// @param[in] index The index of the IOP file to retrieve
		/// @returns The IOP file data by index of IOP file
		std::vector<std::uint8_t> &get_iop_raw_data(std::size_t index);

		/// @brief Returns the object ID of the the faulting object if parsing the object pool failed
		/// @returns The object ID of the faulting object if parsing the object pool failed
		std::uint16_t get_object_pool_faulting_object_id();
		/// @brief Object type byte at a parse failure, or 0xFF if the header was incomplete.
		std::uint8_t get_object_pool_faulting_object_type();

	protected:
		/// @brief Adds an object to the object tree, and replaces an object
		/// if there's already one in the tree with the same ID.
		/// @param[in] objectToAdd The object to add to the object tree
		/// @returns true if the object was added or replaced, otherwise false
		bool add_or_replace_object(std::shared_ptr<VTObject> objectToAdd);

		/// @brief Parses one object in the remaining object pool data
		/// @param[in,out] iopData A pointer to some object pool data
		/// @param[in,out] iopLength The number of bytes remaining in the object pool
		/// @returns true if an object was parsed
		bool parse_next_object(std::uint8_t *&iopData, std::uint32_t &iopLength);

		/// @brief Checks if the object pool contains an object with the supplied object ID
		/// @param[in] objectID The object ID to check for in the object pool
		/// @returns true if an object with the specified ID exists in the object pool
		bool get_object_id_exists(std::uint16_t objectID);

		/// @brief Returns the event ID from a byte. Does validation to ensure that the byte is valid.
		/// If the proprietary range or reserved range is used, it will be considered invalid and event 0 will be returned.
		/// @param[in] eventByte The byte to convert to an event ID
		/// @returns The event ID from a byte, or event 0 if the byte is invalid
		static EventID get_event_from_byte(std::uint8_t eventByte);

		/// @brief Sets the object ID associated with a faulting object during pool parsing
		/// @param[in] value The object ID to set as the faulting object
		void set_object_pool_faulting_object_id(std::uint16_t value);

		/// @brief Parses macro references from IOP data and updates the given object.
		/// Advances iopData and decrements iopLength accordingly.
		/// Note: On failure, iopData and iopLength may have been partially advanced.
		/// @param[in] object The IOP object which is currently parsed
		/// @param[in] numberOfMacrosToFollow The number of macro references deterined by parsing the IOP before the macros section.
		/// @param[in,out] iopData Pointer to the raw IOP data pointing to the start of the macro references of the object.
		/// After the successful parsing the pointer will be set to the next byte after the macro list.
		/// @param[in,out] iopLength The remaining IOP data length to be parsed, will be decremented with the parsed data count.
		/// @returns True if the macro reference parsing is successful otherwise returns false
		bool parse_object_macro_reference(std::shared_ptr<VTObject> object,
		                                  const std::uint8_t numberOfMacrosToFollow,
		                                  std::uint8_t *&iopData,
		                                  std::uint32_t &iopLength) const;

		/// @brief Selects the colour map and palette of the Working Set Special Controls object, if there is a valid one
		void apply_working_set_special_controls();

		/// @brief Takes the parse issues of objects that were parsed apart from this pool
		/// @param[in] received Where the objects were parsed. Its issues replace the ones that this pool has for the same objects
		void take_parse_issues(VirtualTerminalWorkingSetBase &received);

		/// @brief Where the raw record of an object is inside iopFilesRawData
		struct ObjectRecord
		{
			std::size_t file; ///< Index in iopFilesRawData
			std::size_t offset; ///< First byte of the record
			std::size_t length; ///< Length of the record in bytes
		};

		std::mutex managedWorkingSetMutex; ///< A mutex to protect the interface of the managed working set
		VTColourTable workingSetColourTable; ///< This working set's colour table
		std::uint32_t iopSize = 0; ///< Total size of the IOP in bytes
		std::uint32_t transferredIopSize = 0; ///< Total number of IOP bytes transferred
		std::map<std::uint16_t, std::shared_ptr<VTObject>> vtObjectTree; ///< The C++ object representation (deserialized) of the object pool being managed
		std::vector<std::vector<std::uint8_t>> iopFilesRawData; ///< Raw IOP File data from the client
		std::map<std::uint16_t, ObjectRecord> objectRecords; ///< The last raw record received for each object
		std::size_t currentIopFile = 0; ///< Index in iopFilesRawData of the data being parsed
		std::uint16_t workingSetID = NULL_OBJECT_ID; ///< Stores the object ID of the working set object itself
		std::uint16_t specialControlsID = NULL_OBJECT_ID; ///< Stores the object ID of the only Working Set Special Controls object
		std::uint16_t faultingObjectID = NULL_OBJECT_ID; ///< Stores the faulting object ID to send to a client when parsing the pool fails
		std::uint8_t faultingObjectType = 0xFF; ///< Type from the failing raw object header
		std::uint16_t selectedColourMap = NULL_OBJECT_ID; ///< Active per-Working-Set colour remapping
		std::uint16_t selectedColourPalette = NULL_OBJECT_ID; ///< Active VT6 Working Set palette

	private:
		/// @brief In tolerant mode, records an accepted issue
		/// @param[in] objectID The object that carried the invalid value
		/// @param[in] objectType Its object type
		/// @param[in] description What was invalid and what is done instead
		/// @returns true when the parser should continue (tolerant), false to reject (strict)
		bool tolerate(std::uint16_t objectID, VirtualTerminalObjectType objectType, const std::string &description) const;

		ParsePolicy parsePolicy = ParsePolicy::Strict; ///< How invalid values are treated
		mutable std::mutex parseIssuesMutex; ///< Protects parseIssues (written by the parsing thread)
		mutable std::vector<ParseIssue> parseIssues; ///< What the tolerant parser accepted
		std::set<std::uint16_t> parsedObjectIDs; ///< Object IDs seen in the current parse_iop_into_objects call
	};
} // namespace isobus
#endif // ISOBUS_VIRTUAL_TERMINAL_WORKING_SET_BASE_HPP
