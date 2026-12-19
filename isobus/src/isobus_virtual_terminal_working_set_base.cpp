//================================================================================================
/// @file isobus_virtual_terminal_working_set_base.cpp
///
/// @brief Implements a base class for a VT working set that isolates common working set functionality
/// so that things useful to VT designer application and a VT server application can be shared.
/// @author Adrian Del Grosso
///
/// @copyright 2024 The Open-Agriculture Developers
//================================================================================================
#include "isobus/isobus/isobus_virtual_terminal_working_set_base.hpp"

#include "isobus/isobus/can_stack_logger.hpp"
#include "isobus/utility/to_string.hpp"

#include <algorithm>
#include <cstring>

namespace isobus
{
	/// @brief Creates an 8-bit mask for the requested bit.
	/// @param bitIndex The zero-based bit index.
	/// @returns The requested bit mask, or zero if the bit index is invalid.
	static constexpr std::uint8_t get_bit_mask(std::uint_fast8_t bitIndex) noexcept
	{
		return (bitIndex < 8U) ? static_cast<std::uint8_t>(1U << bitIndex) : static_cast<std::uint8_t>(0U);
	}

	/// @brief Applies a mask to an 8-bit value.
	/// @param value The value to mask.
	/// @param mask The mask to apply.
	/// @returns The masked 8-bit value.
	static constexpr std::uint8_t get_masked_value(std::uint8_t value, std::uint_fast16_t mask) noexcept
	{
		return static_cast<std::uint8_t>(value & mask);
	}

	/// @brief Determines whether any bit selected by a mask is set.
	/// @param value The value to inspect.
	/// @param mask The mask selecting the bits to inspect.
	/// @returns true if any selected bit is set, otherwise false.
	static constexpr bool is_bit_set(std::uint8_t value, std::uint_fast16_t mask) noexcept
	{
		return 0 != get_masked_value(value, mask);
	}

	/// @brief Decodes an unsigned 16-bit little-endian value from a byte buffer.
	/// @param data The byte buffer containing the value.
	/// @param index The index of the least-significant byte.
	/// @returns The decoded unsigned 16-bit value.
	static std::uint16_t get_little_endian_uint16(const std::uint8_t *data, std::size_t index) noexcept
	{
		const auto lowByte = static_cast<std::uint16_t>(data[index]);
		const auto highByte = static_cast<std::uint16_t>(data[index + 1]);

		return static_cast<std::uint16_t>(lowByte | static_cast<std::uint16_t>(highByte << 8));
	}

	/// @brief Decodes a signed 16-bit little-endian value from a byte buffer.
	/// @param data The byte buffer containing the value.
	/// @param index The index of the least-significant byte.
	/// @returns The decoded signed 16-bit value.
	static std::int16_t get_little_endian_int16(const std::uint8_t *data, std::size_t index) noexcept
	{
		return static_cast<std::int16_t>(get_little_endian_uint16(data, index));
	}

	/// @brief Decodes an unsigned 32-bit little-endian value from a byte buffer.
	/// @param data The byte buffer containing the value.
	/// @param index The index of the least-significant byte.
	/// @returns The decoded unsigned 32-bit value.
	static std::uint32_t get_little_endian_uint32(const std::uint8_t *data, std::size_t index) noexcept
	{
		return static_cast<std::uint32_t>(data[index]) |
		  (static_cast<std::uint32_t>(data[index + 1]) << 8) |
		  (static_cast<std::uint32_t>(data[index + 2]) << 16) |
		  (static_cast<std::uint32_t>(data[index + 3]) << 24);
	}

	std::uint16_t VirtualTerminalWorkingSetBase::get_object_pool_faulting_object_id()
	{
		std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		return faultingObjectID;
	}

	std::uint8_t VirtualTerminalWorkingSetBase::get_object_pool_faulting_object_type()
	{
		std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		return faultingObjectType;
	}

	void VirtualTerminalWorkingSetBase::add_iop_raw_data(const std::vector<std::uint8_t> &dataToAdd)
	{
		transferredIopSize += dataToAdd.size();
		iopFilesRawData.push_back(dataToAdd);
	}

	std::size_t VirtualTerminalWorkingSetBase::get_number_iop_files() const
	{
		return iopFilesRawData.size();
	}

	std::uint64_t VirtualTerminalWorkingSetBase::get_iop_raw_data_size() const
	{
		std::uint64_t retVal = 0;
		for (const auto &file : iopFilesRawData)
		{
			retVal += file.size();
		}
		return retVal;
	}

	std::vector<std::uint8_t> &VirtualTerminalWorkingSetBase::get_iop_raw_data(std::size_t index)
	{
		return iopFilesRawData.at(index);
	}

	VTColourVector VirtualTerminalWorkingSetBase::get_colour(std::uint8_t colourIndex) const
	{
		std::uint8_t resolvedIndex = colourIndex;
		if (NULL_OBJECT_ID != selectedColourMap)
		{
			auto object = vtObjectTree.find(selectedColourMap);
			if ((vtObjectTree.end() != object) && object->second &&
			    (VirtualTerminalObjectType::ColourMap == object->second->get_object_type()))
			{
				auto map = std::static_pointer_cast<ColourMap>(object->second);
				if (colourIndex < map->get_number_of_colour_indexes())
					resolvedIndex = map->get_colour_map_index(colourIndex);
			}
		}
		if (NULL_OBJECT_ID != selectedColourPalette)
		{
			auto object = vtObjectTree.find(selectedColourPalette);
			if ((vtObjectTree.end() != object) && object->second &&
			    (VirtualTerminalObjectType::ColourPalette == object->second->get_object_type()))
			{
				auto palette = std::static_pointer_cast<ColourPalette>(object->second);
				if (resolvedIndex < palette->get_number_of_colours()) return palette->get_colour(resolvedIndex);
			}
		}
		return workingSetColourTable.get_colour(resolvedIndex);
	}

	bool VirtualTerminalWorkingSetBase::select_colour_map(std::uint16_t objectID)
	{
		if (NULL_OBJECT_ID == objectID)
		{
			selectedColourMap = NULL_OBJECT_ID;
			for (auto &entry : vtObjectTree) if (entry.second && entry.second->get_object_type() == VirtualTerminalObjectType::WorkingSetSpecialControls) std::static_pointer_cast<WorkingSetSpecialControls>(entry.second)->set_colour_map(objectID);
			return true;
		}
		auto object = vtObjectTree.find(objectID);
		if ((vtObjectTree.end() == object) || !object->second ||
		    (VirtualTerminalObjectType::ColourMap != object->second->get_object_type()) ||
		    !object->second->get_is_valid(vtObjectTree))
			return false;
		selectedColourMap = objectID;
		for (auto &entry : vtObjectTree) if (entry.second && entry.second->get_object_type() == VirtualTerminalObjectType::WorkingSetSpecialControls) std::static_pointer_cast<WorkingSetSpecialControls>(entry.second)->set_colour_map(objectID);
		return true;
	}

	std::uint16_t VirtualTerminalWorkingSetBase::get_selected_colour_map() const
	{
		return selectedColourMap;
	}

	bool VirtualTerminalWorkingSetBase::select_colour_palette(std::uint16_t objectID)
	{
		if (NULL_OBJECT_ID == objectID) { selectedColourPalette = NULL_OBJECT_ID; for (auto &entry : vtObjectTree) if (entry.second && entry.second->get_object_type() == VirtualTerminalObjectType::WorkingSetSpecialControls) std::static_pointer_cast<WorkingSetSpecialControls>(entry.second)->set_colour_palette(objectID); return true; }
		auto object = vtObjectTree.find(objectID);
		if ((vtObjectTree.end() == object) || !object->second ||
		    (VirtualTerminalObjectType::ColourPalette != object->second->get_object_type()) ||
		    !object->second->get_is_valid(vtObjectTree)) return false;
		selectedColourPalette = objectID;
		for (auto &entry : vtObjectTree) if (entry.second && entry.second->get_object_type() == VirtualTerminalObjectType::WorkingSetSpecialControls) std::static_pointer_cast<WorkingSetSpecialControls>(entry.second)->set_colour_palette(objectID);
		return true;
	}

	std::uint16_t VirtualTerminalWorkingSetBase::get_selected_colour_palette() const { return selectedColourPalette; }

	void VirtualTerminalWorkingSetBase::reset_external_objects()
	{
		for (auto &[id, object] : vtObjectTree)
		{
			(void)id;
			if (!object) continue;
			if (VirtualTerminalObjectType::ExternalObjectDefinition == object->get_object_type())
				std::static_pointer_cast<ExternalObjectDefinition>(object)->set_enabled(false);
			else if (VirtualTerminalObjectType::ExternalReferenceNAME == object->get_object_type())
				std::static_pointer_cast<ExternalReferenceNAME>(object)->set_enabled(false);
			else if (VirtualTerminalObjectType::ExternalObjectPointer == object->get_object_type())
				std::static_pointer_cast<ExternalObjectPointer>(object)->set_external_object_id(NULL_OBJECT_ID);
		}
	}

	const std::map<std::uint16_t, std::shared_ptr<VTObject>> &VirtualTerminalWorkingSetBase::get_object_tree() const
	{
		return vtObjectTree;
	}

	void VirtualTerminalWorkingSetBase::set_parse_policy(ParsePolicy policy)
	{
		parsePolicy = policy;
	}

	VirtualTerminalWorkingSetBase::ParsePolicy VirtualTerminalWorkingSetBase::get_parse_policy() const
	{
		return parsePolicy;
	}

	std::vector<VirtualTerminalWorkingSetBase::ParseIssue> VirtualTerminalWorkingSetBase::get_parse_issues() const
	{
		const std::lock_guard<std::mutex> lock(parseIssuesMutex);
		return parseIssues;
	}

	void VirtualTerminalWorkingSetBase::clear_parse_issues()
	{
		const std::lock_guard<std::mutex> lock(parseIssuesMutex);
		parseIssues.clear();
	}

	bool VirtualTerminalWorkingSetBase::tolerate(std::uint16_t objectID, VirtualTerminalObjectType objectType, const std::string &description) const
	{
		if (ParsePolicy::Tolerant != parsePolicy)
		{
			return false;
		}
		LOG_WARNING("[WS]: Accepted object " + isobus::to_string(static_cast<int>(objectID)) + ": " + description);
		const std::lock_guard<std::mutex> lock(parseIssuesMutex);
		constexpr std::size_t MAX_RECORDED_ISSUES = 1024; // Bounds memory for a pool full of invalid values
		if (parseIssues.size() < MAX_RECORDED_ISSUES)
		{
			parseIssues.push_back({ objectID, static_cast<std::uint8_t>(objectType), description });
		}
		return true;
	}

	bool VirtualTerminalWorkingSetBase::add_or_replace_object(std::shared_ptr<VTObject> objectToAdd)
	{
		bool retVal = false;

		if (nullptr != objectToAdd)
		{
			// Object IDs shall be unique in a pool (ISO 11783-6 B.1). The last one wins, as before;
			// a later object pool transfer may still replace objects of an earlier one.
			if (!parsedObjectIDs.insert(objectToAdd->get_id()).second)
			{
				(void)tolerate(objectToAdd->get_id(), objectToAdd->get_object_type(), "duplicate object ID in the same object pool; the last definition is used");
			}
			vtObjectTree[objectToAdd->get_id()] = objectToAdd;
			retVal = true;
		}
		return retVal;
	}

	bool VirtualTerminalWorkingSetBase::parse_next_object(std::uint8_t *&iopData, std::uint32_t &iopLength)
	{
		bool retVal = false;

		if (iopLength > 3)
		{
			// We at least have object ID and type
			auto decodedID = get_little_endian_uint16(iopData, 0);
			auto decodedType = static_cast<VirtualTerminalObjectType>(iopData[2]);

			switch (decodedType)
			{
				case VirtualTerminalObjectType::WorkingSet:
				{
					if ((NULL_OBJECT_ID == workingSetID) || (decodedID == workingSetID))
					{
						workingSetID = decodedID;
						auto tempObject = std::make_shared<WorkingSet>();

						if (iopLength >= tempObject->get_minumum_object_length())
						{
							tempObject->set_id(decodedID);
							tempObject->set_background_color(iopData[3]);
							tempObject->set_selectable(iopData[4]);
							tempObject->set_active_mask(get_little_endian_uint16(iopData, 5));

							// Now add child objects
							const std::uint8_t childrenToFollow = iopData[7];
							const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
							const std::uint8_t numberOfMacrosToFollow = iopData[8];
							const std::uint8_t numberOfLanguagesToFollow = iopData[9];
							iopLength -= 10; // Subtract the bytes we've processed so far.
							iopData += 10; // Move the pointer

							if (iopLength >= sizeOfChildren)
							{
								for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
								{
									auto childID = get_little_endian_uint16(iopData, 0);
									auto childX = get_little_endian_int16(iopData, 2);
									auto childY = get_little_endian_int16(iopData, 4);
									tempObject->add_child(childID, childX, childY);
									iopLength -= 6;
									iopData += 6;
								}

								// Next, parse macro list
								retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
								if (retVal)
								{
									// Next, parse language list
									if (iopLength >= static_cast<std::uint16_t>(numberOfLanguagesToFollow * 2))
									{
										for (std::uint_fast8_t i = 0; i < numberOfLanguagesToFollow; i++)
										{
											std::string langCode;
											langCode.push_back(static_cast<char>(iopData[0]));
											langCode.push_back(static_cast<char>(iopData[1]));
											iopLength -= 2;
											iopData += 2;
											tempObject->add_language_code(langCode);
											LOG_DEBUG("[WS]: IOP Language parsed: " + langCode);
										}
										retVal = true;
									}
									else
									{
										retVal = false;
										LOG_ERROR("[WS]: Not enough IOP data to parse working set language codes for object " + isobus::to_string(static_cast<int>(decodedID)));
									}
								}
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse working set children for object " + isobus::to_string(static_cast<int>(decodedID)));
							}
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse working set object " + isobus::to_string(static_cast<int>(decodedID)));
						}

						if (retVal)
						{
							retVal = add_or_replace_object(tempObject);
						}
					}
					else
					{
						LOG_ERROR("[WS]: Multiple working set objects are not allowed in the object pool. Faulting object " + isobus::to_string(static_cast<int>(decodedID)));
					}
				}
				break;

				case VirtualTerminalObjectType::DataMask:
				{
					auto tempObject = std::make_shared<DataMask>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);
						tempObject->set_soft_key_mask(get_little_endian_uint16(iopData, 4));
						// Now add child objects
						const std::uint8_t childrenToFollow = iopData[6];
						const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
						const std::uint8_t numberOfMacrosToFollow = iopData[7];
						iopLength -= 8; // Subtract the bytes we've processed so far.
						iopData += 8; // Move the pointer

						if (iopLength >= sizeOfChildren)
						{
							for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								std::int16_t childX = get_little_endian_int16(iopData, 2);
								std::int16_t childY = get_little_endian_int16(iopData, 4);
								tempObject->add_child(childID, childX, childY);
								iopLength -= 6;
								iopData += 6;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse data mask children for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse data mask object for object " + isobus::to_string(static_cast<int>(decodedID)));
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AlarmMask:
				{
					auto tempObject = std::make_shared<AlarmMask>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);
						tempObject->set_soft_key_mask(get_little_endian_uint16(iopData, 4));

						// Tolerant: an undefined priority or acoustic signal becomes the most
						// prominent one, so the alarm is never hidden or silenced by mistake.
						std::uint8_t priority = iopData[6];
						if ((priority > static_cast<std::uint8_t>(AlarmMask::Priority::Low)) &&
						    tolerate(decodedID, decodedType, "undefined alarm priority " + isobus::to_string(static_cast<int>(priority)) + "; High is used"))
						{
							priority = static_cast<std::uint8_t>(AlarmMask::Priority::High);
						}
						std::uint8_t acousticSignal = iopData[7];
						if ((acousticSignal > static_cast<std::uint8_t>(AlarmMask::AcousticSignal::None)) &&
						    tolerate(decodedID, decodedType, "undefined acoustic signal " + isobus::to_string(static_cast<int>(acousticSignal)) + "; Highest priority is used"))
						{
							acousticSignal = static_cast<std::uint8_t>(AlarmMask::AcousticSignal::Highest);
						}

						if (priority <= static_cast<std::uint8_t>(AlarmMask::Priority::Low))
						{
							tempObject->set_mask_priority(static_cast<AlarmMask::Priority>(priority));

							if (acousticSignal <= static_cast<std::uint8_t>(AlarmMask::AcousticSignal::None))
							{
								// The pool's acoustic signal was validated but never stored, so every alarm
								// sounded with the default (Highest), even when the pool asked for None.
								tempObject->set_signal_priority(static_cast<AlarmMask::AcousticSignal>(acousticSignal));

								// Now add child objects
								const std::uint8_t childrenToFollow = iopData[8];
								const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
								const std::uint8_t numberOfMacrosToFollow = iopData[9];
								iopLength -= 10; // Subtract the bytes we've processed so far.
								iopData += 10; // Move the pointer

								if (iopLength >= sizeOfChildren)
								{
									for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
									{
										auto childID = get_little_endian_uint16(iopData, 0);
										auto childX = get_little_endian_int16(iopData, 2);
										auto childY = get_little_endian_int16(iopData, 4);
										tempObject->add_child(childID, childX, childY);
										iopLength -= 6;
										iopData += 6;
									}

									// Next, parse macro list
									retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
								}
								else
								{
									LOG_ERROR("[WS]: Not enough IOP data to parse alarm mask children for object " + isobus::to_string(static_cast<int>(decodedID)));
								}
							}
							else
							{
								LOG_ERROR("[WS]: Invalid acoustic signal priority " +
								          isobus::to_string(static_cast<int>(iopData[7])) +
								          " specified for alarm mask object " +
								          isobus::to_string(static_cast<int>(decodedID)));
							}
						}
						else
						{
							LOG_ERROR("[WS]: Invalid alarm mask priority " +
							          isobus::to_string(static_cast<int>(iopData[6])) +
							          " specified for alarm mask object" +
							          isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse alarm mask object for object " + isobus::to_string(static_cast<int>(decodedID)));
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::Container:
				{
					auto tempObject = std::make_shared<Container>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_hidden(0 != iopData[7]);

						if (iopData[7] > 1)
						{
							LOG_WARNING("[WS]: Container " +
							            isobus::to_string(static_cast<int>(decodedID)) +
							            " hidden attribute is not a supported value. Assuming that it is hidden.");
						}

						// Now add child objects
						const std::uint8_t childrenToFollow = iopData[8];
						const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
						const std::uint8_t numberOfMacrosToFollow = iopData[9];
						iopLength -= 10; // Subtract the bytes we've processed so far.
						iopData += 10; // Move the pointer

						if (iopLength >= sizeOfChildren)
						{
							for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								auto childX = get_little_endian_int16(iopData, 2);
								auto childY = get_little_endian_int16(iopData, 4);
								tempObject->add_child(childID, childX, childY);
								iopLength -= 6;
								iopData += 6;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse container children for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse container object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::WindowMask:
				{
					auto tempObject = std::make_shared<WindowMask>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						retVal = true;
						tempObject->set_id(decodedID);

						if ((iopData[3] != 1) && (iopData[3] != 2))
						{
							LOG_WARNING("[WS]: Unknown window mask width for object %u. Allowed range is 1-2.", decodedID);
						}
						tempObject->set_width(iopData[3]);

						if ((iopData[4] < 1) || (iopData[4] > 6))
						{
							LOG_WARNING("[WS]: Unknown window mask height for object %u. Allowed range is 1-6.", decodedID);
						}
						tempObject->set_height(iopData[4]);

						if (iopData[5] > 18)
						{
							LOG_ERROR("[WS]: Unknown window mask type for object %u. Allowed range is 1-18.", decodedID);
							retVal = tolerate(decodedID, decodedType, "undefined window mask type " + isobus::to_string(static_cast<int>(iopData[5])) + "; Freeform is used");
							if (retVal)
							{
								tempObject->set_window_type(WindowMask::WindowType::Freeform);
							}
						}
						else
						{
							tempObject->set_window_type(static_cast<WindowMask::WindowType>(iopData[5]));
						}

						if (retVal)
						{
							tempObject->set_background_color(iopData[6]);
							tempObject->set_options(iopData[7]);

							const auto name = get_little_endian_uint16(iopData, 8);
							const auto title = get_little_endian_uint16(iopData, 10);
							const auto icon = get_little_endian_uint16(iopData, 12);

							tempObject->set_name_object_id(name);
							tempObject->set_title_object_id(title);
							tempObject->set_icon_object_id(icon);

							const std::uint8_t numberOfObjectReferences = iopData[14];
							const std::uint8_t numberOfChildObjects = iopData[15];
							const std::uint8_t numberOfMacrosToFollow = iopData[16];
							const auto sizeOfChildren = static_cast<std::uint16_t>(numberOfChildObjects * 6); // ID, X, Y 2 bytes each

							switch (tempObject->get_window_type())
							{
								case WindowMask::WindowType::StringOutputValue1x1:
								case WindowMask::WindowType::NumericOutputValueNoUnits1x1:
								case WindowMask::WindowType::SingleButton1x1:
								case WindowMask::WindowType::StringInputValue1x1:
								case WindowMask::WindowType::SingleButton2x1:
								case WindowMask::WindowType::HorizontalLinearBarGraphNoUnits2x1:
								case WindowMask::WindowType::NumericOutputValueNoUnits2x1:
								case WindowMask::WindowType::NumericInputValueNoUnits1x1:
								case WindowMask::WindowType::HorizontalLinearBarGraphNoUnits1x1:
								case WindowMask::WindowType::StringOutputValue2x1:
								case WindowMask::WindowType::StringInputValue2x1:
								case WindowMask::WindowType::NumericInputValueNoUnits2x1:
								{
									if (1 != numberOfObjectReferences)
									{
										LOG_ERROR("[WS]: Window mask %u has an invalid number of object references. Value must be exactly 1.", decodedID);
									}
								}
								break;

								case WindowMask::WindowType::NumericOutputValueWithUnits1x1:
								case WindowMask::WindowType::DoubleButton2x1:
								case WindowMask::WindowType::NumericInputValueWithUnits1x1:
								case WindowMask::WindowType::NumericOutputValueWithUnits2x1:
								case WindowMask::WindowType::NumericInputValueWithUnits2x1:
								case WindowMask::WindowType::DoubleButton1x1:
								{
									if (2 != numberOfObjectReferences)
									{
										LOG_ERROR("[WS]: Window mask %u has an invalid number of object references. Value must be exactly 2.", decodedID);
									}
								}
								break;

								case WindowMask::WindowType::Freeform:
								{
									if (0 != numberOfObjectReferences)
									{
										LOG_ERROR("[WS]: Window mask %u has an invalid number of object references. Value must be exactly 0.", decodedID);
									}
								}
								break;
							}

							iopLength -= tempObject->get_minumum_object_length(); // Subtract the bytes we've processed so far.
							iopData += tempObject->get_minumum_object_length(); // Move the pointer

							if (iopLength >= static_cast<std::uint32_t>(2 * numberOfObjectReferences))
							{
								for (std::uint_fast8_t i = 0; i < numberOfObjectReferences; i++)
								{
									auto childID = get_little_endian_uint16(iopData, 0);
									tempObject->add_child(childID, 0, 0);
									iopLength -= 2;
									iopData += 2;
								}

								if (iopLength >= sizeOfChildren)
								{
									for (std::uint_fast8_t i = 0; i < numberOfChildObjects; i++)
									{
										auto childID = get_little_endian_uint16(iopData, 0);
										std::int16_t childX = get_little_endian_int16(iopData, 2);
										std::int16_t childY = get_little_endian_int16(iopData, 4);
										tempObject->add_child(childID, childX, childY);
										iopLength -= 6;
										iopData += 6;
									}

									// Next, parse macro list
									retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
								}
								else
								{
									LOG_ERROR("[WS]: Not enough IOP data to parse children for object " + isobus::to_string(static_cast<int>(decodedID)));
									retVal = false;
								}
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse object references for object " + isobus::to_string(static_cast<int>(decodedID)));
								retVal = false;
							}

							if (retVal)
							{
								retVal = add_or_replace_object(tempObject);
							}
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse window mask object.");
					}
				}
				break;

				case VirtualTerminalObjectType::SoftKeyMask:
				{
					auto tempObject = std::make_shared<SoftKeyMask>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);

						// Now add child objects
						const std::uint8_t childrenToFollow = iopData[4];
						const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 2); // ID 2 bytes
						const std::uint8_t numberOfMacrosToFollow = iopData[5];
						iopLength -= 6; // Subtract the bytes we've processed so far.
						iopData += 6; // Move the pointer

						if (iopLength >= sizeOfChildren)
						{
							// For soft key masks, no x,y positions are included
							for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								tempObject->add_child(childID, 0, 0);
								iopLength -= 2;
								iopData += 2;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse soft key mask children for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse soft key mask object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::Key:
				{
					auto tempObject = std::make_shared<Key>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);
						tempObject->set_key_code(iopData[4]);

						// Now add child objects
						const std::uint8_t childrenToFollow = iopData[5];
						const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
						const std::uint8_t numberOfMacrosToFollow = iopData[6];
						iopLength -= 7; // Subtract the bytes we've processed so far.
						iopData += 7; // Move the pointer

						if (iopLength >= sizeOfChildren)
						{
							for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								auto childX = get_little_endian_int16(iopData, 2);
								auto childY = get_little_endian_int16(iopData, 4);
								tempObject->add_child(childID, childX, childY);
								iopLength -= 6;
								iopData += 6;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse key children for object" + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to key object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::Button:
				{
					auto tempObject = std::make_shared<Button>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_background_color(iopData[7]);
						tempObject->set_border_colour(iopData[8]);
						tempObject->set_key_code(iopData[9]);
						tempObject->set_options(iopData[10]);

						// Now add child objects
						const std::uint8_t childrenToFollow = iopData[11];
						const auto sizeOfChildren = static_cast<std::uint16_t>(childrenToFollow * 6); // ID, X, Y 2 bytes each
						const std::uint8_t numberOfMacrosToFollow = iopData[12];
						iopLength -= 13; // Subtract the bytes we've processed so far.
						iopData += 13; // Move the pointer

						if (iopLength >= sizeOfChildren)
						{
							for (std::uint_fast8_t i = 0; i < childrenToFollow; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								std::int16_t childX = get_little_endian_int16(iopData, 2);
								std::int16_t childY = get_little_endian_int16(iopData, 4);
								tempObject->add_child(childID, childX, childY);
								iopLength -= 6;
								iopData += 6;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse button children for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse button object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::KeyGroup:
				{
					auto tempObject = std::make_shared<KeyGroup>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_options(iopData[3]);
						tempObject->set_name_object_id(get_little_endian_uint16(iopData, 4)); // Output string for the object's name/label
						tempObject->set_key_group_icon(get_little_endian_uint16(iopData, 6));

						// Parse children. Both counts come before the lists (Table B.63).
						const std::uint8_t numberChildrenToFollow = iopData[8];
						const std::uint8_t numberOfMacrosToFollow = iopData[9];
						iopLength -= 10;
						iopData += 10;

						if (iopLength >= static_cast<std::uint32_t>(numberChildrenToFollow) * 2)
						{
							if ((numberChildrenToFollow <= KeyGroup::MAX_CHILD_KEYS) ||
							    tolerate(decodedID, decodedType, "key group with " + isobus::to_string(static_cast<int>(numberChildrenToFollow)) + " keys; only the first " + isobus::to_string(static_cast<int>(KeyGroup::MAX_CHILD_KEYS)) + " are used"))
							{
								for (std::uint_fast8_t i = 0; i < numberChildrenToFollow; i++)
								{
									if (i < KeyGroup::MAX_CHILD_KEYS)
									{
										tempObject->add_child(get_little_endian_uint16(iopData, 0), 0, 0);
									}
									iopLength -= 2;
									iopData += 2;
								}

								retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
							}
							else
							{
								LOG_ERROR("[WS]: Key group " + isobus::to_string(static_cast<int>(decodedID)) + " has too many child key objects! Only 4 are permitted.");
							}
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse key group object children");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse key group object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::InputBoolean:
				{
					auto tempObject = std::make_shared<InputBoolean>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);
						tempObject->set_width(get_little_endian_uint16(iopData, 4));
						tempObject->set_height(get_little_endian_uint16(iopData, 4));
						tempObject->set_foreground_colour_object_id(get_little_endian_uint16(iopData, 6)); // Child Font Attribute
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 8)); // Add variable reference
						tempObject->set_value(iopData[10]);
						tempObject->set_enabled(iopData[11]);

						// No children list to parse

						// Next, parse macro list
						const std::uint8_t numberOfMacrosToFollow = iopData[12];
						iopData += 13;
						iopLength -= 13;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse input boolean object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::InputString:
				{
					auto tempObject = std::make_shared<InputString>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_background_color(iopData[7]);
						tempObject->set_font_attributes(get_little_endian_uint16(iopData, 8));
						tempObject->set_input_attributes(get_little_endian_uint16(iopData, 10));
						tempObject->set_options(iopData[12]);
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 13)); // Number variable
						tempObject->set_justification_bitfield(iopData[15]);

						const std::size_t lengthOfStringObject = iopData[16];
						const std::int64_t iopLengthRemaining = iopLength - 17; // Use larger signed int to detect negative rollover

						if (iopLengthRemaining >= static_cast<std::int64_t>(lengthOfStringObject + 2)) // +2 is for enabled byte and number of macros to follow
						{
							std::string tempString;
							tempString.reserve(lengthOfStringObject);

							for (std::uint_fast16_t i = 0; i < lengthOfStringObject; i++)
							{
								tempString.push_back(static_cast<char>(iopData[17 + i]));
							}
							tempObject->set_value(tempString);

							tempObject->set_enabled(iopData[17 + lengthOfStringObject]);
							iopData += 18 + lengthOfStringObject;
							iopLength -= 18 + static_cast<std::uint32_t>(lengthOfStringObject);

							// Next, parse macro list
							const std::uint8_t numberOfMacrosToFollow = iopData[0];

							iopData++;
							iopLength--;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse input string object value");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse input string object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::InputNumber:
				{
					auto tempObject = std::make_shared<InputNumber>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_background_color(iopData[7]);
						tempObject->set_font_attributes(get_little_endian_uint16(iopData, 8));
						tempObject->set_options(iopData[10]);
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 11)); // Number variable
						tempObject->set_value(get_little_endian_uint32(iopData, 13));
						tempObject->set_minimum_value(get_little_endian_uint32(iopData, 17));
						tempObject->set_maximum_value(get_little_endian_uint32(iopData, 21));
						tempObject->set_offset(get_little_endian_uint32(iopData, 25));
						float tempFloat = 0;
						std::uint8_t floatBuffer[4] = {
							iopData[29],
							iopData[30],
							iopData[31],
							iopData[32]
						};
						std::memcpy(&tempFloat, &floatBuffer, 4); // TODO Feels kinda bad...

						tempObject->set_scale(tempFloat);
						tempObject->set_number_of_decimals(iopData[33]);
						tempObject->set_format(0 != iopData[34]);

						if (iopData[34] > 1)
						{
							LOG_WARNING("[WS]: Input number " + isobus::to_string(static_cast<int>(decodedID)) + " format byte has undefined value. Setting to exponential format.");
						}

						tempObject->set_justification_bitfield(iopData[35]);
						tempObject->set_options2(iopData[36]);

						// Parse macros
						const std::uint8_t numberOfMacrosToFollow = iopData[37];
						iopLength -= 38;
						iopData += 38;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse input number object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::InputList:
				{
					auto tempObject = std::make_shared<InputList>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 7)); // Number variable
						tempObject->set_value(iopData[9]);
						tempObject->set_options(iopData[11]);

						// Parse children
						const std::uint8_t numberOfListItems = iopData[10];
						iopData += 12;
						iopLength -= 12;

						const std::uint8_t numberOfMacrosToFollow = iopData[0];
						iopData++;
						iopLength--;

						if (iopLength >= static_cast<std::uint16_t>(2 * numberOfListItems))
						{
							for (std::uint_fast8_t i = 0; i < numberOfListItems; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								tempObject->add_child(childID, 0, 0);
								iopLength -= 2;
								iopData += 2;
							}

							// Next, parse macro list
							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse children of input list object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse input list object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputString:
				{
					auto tempObject = std::make_shared<OutputString>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_background_color(iopData[7]);
						tempObject->set_font_attributes(get_little_endian_uint16(iopData, 8));
						tempObject->set_options(iopData[10]);
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 11)); // String Variable
						tempObject->set_justification_bitfield(iopData[13]);

						const auto stringLengthToFollow = get_little_endian_uint16(iopData, 14);
						std::string tempString;
						tempString.reserve(stringLengthToFollow);
						iopData += 16;
						iopLength -= 16;

						if (iopLength > stringLengthToFollow) // The number of macros follows the string
						{
							for (std::uint_fast16_t i = 0; i < stringLengthToFollow; i++)
							{
								tempString.push_back(static_cast<char>(iopData[0]));
								iopData++;
								iopLength--;
							}
							tempObject->set_value(tempString);

							// Parse macros
							const std::uint8_t numberOfMacrosToFollow = iopData[0];
							iopData++;
							iopLength--;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse output string object value");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output string object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputNumber:
				{
					auto tempObject = std::make_shared<OutputNumber>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_background_color(iopData[7]);
						tempObject->set_font_attributes(get_little_endian_uint16(iopData, 8));
						tempObject->set_options(iopData[10]);
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 11)); // Number Variable
						tempObject->set_value(get_little_endian_uint32(iopData, 13));
						tempObject->set_offset(get_little_endian_uint32(iopData, 17));
						float tempFloat = 0;
						std::uint8_t floatBuffer[4] = {
							iopData[21],
							iopData[22],
							iopData[23],
							iopData[24]
						};
						std::memcpy(&tempFloat, &floatBuffer, 4); // TODO Feels kinda bad...

						tempObject->set_scale(tempFloat);
						tempObject->set_number_of_decimals(iopData[25]);
						tempObject->set_format(0 != iopData[26]);

						if (iopData[26] > 1)
						{
							LOG_WARNING("[WS]: Output number " +
							            isobus::to_string(static_cast<int>(decodedID)) +
							            " format byte has undefined value. Setting to exponential format.");
						}
						tempObject->set_justification_bitfield(iopData[27]);

						// Parse Macros
						const std::uint8_t numberOfMacrosToFollow = iopData[28];
						iopLength -= 29;
						iopData += 29;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output number object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputList:
				{
					auto tempObject = std::make_shared<OutputList>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 7));
						tempObject->set_value(iopData[9]);

						// Parse children
						const std::uint8_t numberOfListItems = iopData[10];
						const std::uint8_t numberOfMacrosToFollow = iopData[11];
						iopData += 12;
						iopLength -= 12;

						if (iopLength >= static_cast<std::uint16_t>(2 * numberOfListItems))
						{
							for (std::uint_fast8_t i = 0; i < numberOfListItems; i++)
							{
								auto childID = get_little_endian_uint16(iopData, 0);
								tempObject->add_child(childID, 0, 0);
								iopLength -= 2;
								iopData += 2;
							}

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse children for output list object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output list object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputLine:
				{
					auto tempObject = std::make_shared<OutputLine>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_line_attributes(get_little_endian_uint16(iopData, 3));
						tempObject->set_width(get_little_endian_uint16(iopData, 5));
						tempObject->set_height(get_little_endian_uint16(iopData, 7));

						if (iopData[9] <= 1)
						{
							tempObject->set_line_direction(static_cast<OutputLine::LineDirection>(iopData[9]));
						}
						else
						{
							LOG_ERROR("[WS]: Unknown output line direction in object %u", decodedID);
							(void)tolerate(decodedID, decodedType, "undefined line direction " + isobus::to_string(static_cast<int>(iopData[9])) + "; top left to bottom right is used");
						}

						iopData += 10;
						iopLength -= 10;

						// Parse macros
						const std::uint8_t numberOfMacrosToFollow = iopData[0];
						iopData++;
						iopLength--;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output line object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputRectangle:
				{
					auto tempObject = std::make_shared<OutputRectangle>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_line_attributes(get_little_endian_uint16(iopData, 3));
						tempObject->set_width(get_little_endian_uint16(iopData, 5));
						tempObject->set_height(get_little_endian_uint16(iopData, 7));
						tempObject->set_line_suppression_bitfield(iopData[9]);
						tempObject->set_fill_attributes(get_little_endian_uint16(iopData, 10));
						iopData += 12;
						iopLength -= 12;

						// Parse macros
						const std::uint8_t numberOfMacrosToFollow = iopData[0];
						iopData++;
						iopLength--;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output rectangle object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputEllipse:
				{
					auto tempObject = std::make_shared<OutputEllipse>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_line_attributes(get_little_endian_uint16(iopData, 3));
						tempObject->set_width(get_little_endian_uint16(iopData, 5));
						tempObject->set_height(get_little_endian_uint16(iopData, 7));

						std::uint8_t ellipseType = iopData[9];
						if ((ellipseType > static_cast<std::uint8_t>(OutputEllipse::EllipseType::ClosedEllipseSection)) &&
						    tolerate(decodedID, decodedType, "undefined ellipse type " + isobus::to_string(static_cast<int>(ellipseType)) + "; Closed is used"))
						{
							ellipseType = static_cast<std::uint8_t>(OutputEllipse::EllipseType::Closed);
						}

						if (ellipseType <= static_cast<std::uint8_t>(OutputEllipse::EllipseType::ClosedEllipseSection))
						{
							tempObject->set_ellipse_type(static_cast<OutputEllipse::EllipseType>(ellipseType));
							tempObject->set_start_angle(iopData[10]);
							tempObject->set_end_angle(iopData[11]);
							tempObject->set_fill_attributes(get_little_endian_uint16(iopData, 12));
							iopData += 14;
							iopLength -= 14;

							// Parse macros
							const std::uint8_t numberOfMacrosToFollow = iopData[0];
							iopData++;
							iopLength--;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Output Ellipse type is undefined for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output ellipse object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputPolygon:
				{
					auto tempObject = std::make_shared<OutputPolygon>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_line_attributes(get_little_endian_uint16(iopData, 7));
						tempObject->set_fill_attributes(get_little_endian_uint16(iopData, 9));

						std::uint8_t polygonType = iopData[11];
						if ((polygonType > 3) &&
						    tolerate(decodedID, decodedType, "undefined polygon type " + isobus::to_string(static_cast<int>(polygonType)) + "; Complex is used"))
						{
							polygonType = static_cast<std::uint8_t>(OutputPolygon::PolygonType::Complex);
						}

						if (polygonType <= 3)
						{
							tempObject->set_type(static_cast<OutputPolygon::PolygonType>(polygonType));

							const std::uint8_t numberOfPoints = iopData[12];
							const std::uint8_t numberOfMacrosToFollow = iopData[13];
							iopLength -= 14;
							iopData += 14;

							if (numberOfPoints < 3)
							{
								LOG_WARNING("[WS]: Output Polygon must have at least 3 points. Polygon %u will not be drawable.", decodedID);
							}

							if (iopLength >= static_cast<std::uint16_t>(numberOfPoints * 4))
							{
								for (std::uint_fast8_t i = 0; i < numberOfPoints; i++)
								{
									tempObject->add_point(get_little_endian_uint16(iopData, 0), get_little_endian_uint16(iopData, 2));
									iopLength -= 4;
									iopData += 4;
								}

								retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse output polygon child points for object " + isobus::to_string(static_cast<int>(decodedID)));
							}
						}
						else
						{
							LOG_ERROR("[WS]: Polygon type is undefined for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output polygon object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputMeter:
				{
					auto tempObject = std::make_shared<OutputMeter>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(tempObject->get_width());
						tempObject->set_needle_colour(iopData[5]);
						tempObject->set_border_colour(iopData[6]);
						tempObject->set_arc_and_tick_colour(iopData[7]);
						tempObject->set_options(iopData[8]);
						tempObject->set_number_of_ticks(iopData[9]);
						tempObject->set_start_angle(iopData[10]);
						tempObject->set_end_angle(iopData[11]);
						tempObject->set_min_value(get_little_endian_uint16(iopData, 12));
						tempObject->set_max_value(get_little_endian_uint16(iopData, 14));
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 16)); // Number Variable
						tempObject->set_value(get_little_endian_uint16(iopData, 18));
						const std::uint8_t numberOfMacrosToFollow = iopData[20];
						iopData += 21;
						iopLength -= 21;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output meter object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputLinearBarGraph:
				{
					auto tempObject = std::make_shared<OutputLinearBarGraph>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_colour(iopData[7]);
						tempObject->set_target_line_colour(iopData[8]);
						tempObject->set_options(iopData[9]);
						tempObject->set_number_of_ticks(iopData[10]);
						tempObject->set_min_value(get_little_endian_uint16(iopData, 11));
						tempObject->set_max_value(get_little_endian_uint16(iopData, 13));
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 15)); // Number Variable
						tempObject->set_value(get_little_endian_uint16(iopData, 17));
						tempObject->set_target_value_reference(get_little_endian_uint16(iopData, 19));
						tempObject->set_target_value(get_little_endian_uint16(iopData, 21));
						const std::uint8_t numberOfMacrosToFollow = iopData[23];
						iopData += 24;
						iopLength -= 24;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output linear bar graph object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::OutputArchedBarGraph:
				{
					auto tempObject = std::make_shared<OutputArchedBarGraph>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_height(get_little_endian_uint16(iopData, 5));
						tempObject->set_colour(iopData[7]);
						tempObject->set_target_line_colour(iopData[8]);
						tempObject->set_options(iopData[9]);
						tempObject->set_start_angle(iopData[10]);
						tempObject->set_end_angle(iopData[11]);
						tempObject->set_bar_graph_width(get_little_endian_uint16(iopData, 12));
						tempObject->set_min_value(get_little_endian_uint16(iopData, 14));
						tempObject->set_max_value(get_little_endian_uint16(iopData, 16));
						tempObject->set_variable_reference(get_little_endian_uint16(iopData, 18)); // Number Variable
						tempObject->set_value(get_little_endian_uint16(iopData, 20));
						tempObject->set_target_value_reference(get_little_endian_uint16(iopData, 22));
						tempObject->set_target_value(get_little_endian_uint16(iopData, 24));
						const std::uint8_t numberOfMacrosToFollow = iopData[26];
						iopData += 27;
						iopLength -= 27;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse output arched bar graph object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::GraphicsContext:
				{
					auto tempObject = std::make_shared<GraphicsContext>();
					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->viewportWidth = get_little_endian_uint16(iopData, 3);
						tempObject->viewportHeight = get_little_endian_uint16(iopData, 5);
						tempObject->viewportX = get_little_endian_int16(iopData, 7);
						tempObject->viewportY = get_little_endian_int16(iopData, 9);
						tempObject->canvasWidth = get_little_endian_uint16(iopData, 11);
						tempObject->canvasHeight = get_little_endian_uint16(iopData, 13);
						const std::uint32_t zoomBits = get_little_endian_uint32(iopData, 15);
						std::memcpy(&tempObject->viewportZoom, &zoomBits, sizeof(float));
						tempObject->cursorX = get_little_endian_int16(iopData, 19);
						tempObject->cursorY = get_little_endian_int16(iopData, 21);
						tempObject->foregroundColour = iopData[23];
						tempObject->backgroundColour = iopData[24];
						tempObject->fontAttributes = get_little_endian_uint16(iopData, 25);
						tempObject->lineAttributes = get_little_endian_uint16(iopData, 27);
						tempObject->fillAttributes = get_little_endian_uint16(iopData, 29);
						// B.59 has Format, Options, Transparency in bytes 32-34;
						// it does not carry a macro-count byte or macro references.
						tempObject->format = iopData[31];
						tempObject->options = iopData[32];
						tempObject->transparencyColour = iopData[33];
						iopData += tempObject->get_minumum_object_length();
						iopLength -= tempObject->get_minumum_object_length();
						retVal = true;
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse graphics context object");
					}
					if (retVal)
						retVal = add_or_replace_object(tempObject);
				}
				break;

				case VirtualTerminalObjectType::Animation:
				{
					auto object = std::make_shared<Animation>();
					if (iopLength >= object->get_minumum_object_length())
					{
						object->set_id(decodedID);
						object->set_width(get_little_endian_uint16(iopData, 3));
						object->set_height(get_little_endian_uint16(iopData, 5));
						object->refreshInterval = get_little_endian_uint16(iopData, 7);
						object->value = iopData[9]; object->enabled = iopData[10] != 0;
						object->firstChildIndex = iopData[11]; object->lastChildIndex = iopData[12];
						object->defaultChildIndex = iopData[13]; object->options = iopData[14];
						const auto count = iopData[15]; const auto macros = iopData[16];
						if ((iopData[10] <= 1) && (iopData[14] <= 7))
						{
							iopData += object->get_minumum_object_length(); iopLength -= object->get_minumum_object_length(); retVal = true;
							for (std::uint16_t n = 0; retVal && n < count; ++n)
							{
								if (iopLength < 6) { retVal = false; break; }
								object->add_child(get_little_endian_uint16(iopData, 0), get_little_endian_int16(iopData, 2), get_little_endian_int16(iopData, 4));
								iopData += 6; iopLength -= 6;
							}
							if (retVal) retVal = parse_object_macro_reference(object, macros, iopData, iopLength);
						}
					}
					if (retVal) retVal = add_or_replace_object(object);
				}
				break;

				case VirtualTerminalObjectType::PictureGraphic:
				{
					auto tempObject = std::make_shared<PictureGraphic>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_width(get_little_endian_uint16(iopData, 3));
						tempObject->set_actual_width(get_little_endian_uint16(iopData, 5));
						tempObject->set_actual_height(get_little_endian_uint16(iopData, 7));
						tempObject->set_target_width(tempObject->get_width());

						const std::uint8_t pictureFormat = iopData[9];
						tempObject->set_options(iopData[10]);
						tempObject->set_transparency_colour(iopData[11]);
						const std::uint32_t rawDataBytes = get_little_endian_uint32(iopData, 12);
						const std::uint8_t numberOfMacrosToFollow = iopData[16];
						const bool runLengthEncoded = tempObject->get_option(PictureGraphic::Options::RunLengthEncoded);
						const std::size_t numberOfPixels = static_cast<std::size_t>(tempObject->get_actual_width()) * tempObject->get_actual_height();
						iopData += 17;
						iopLength -= 17;

						if (iopLength >= rawDataBytes)
						{
							// The raw data length is in the header, so a picture whose pixels cannot be
							// decoded can be skipped. It stays in the pool without pixels (not drawn), so
							// the objects that reference it still resolve.
							std::string undecodable;

							if (pictureFormat > static_cast<std::uint8_t>(PictureGraphic::Format::EightBitColour))
							{
								undecodable = "undefined picture format " + isobus::to_string(static_cast<int>(pictureFormat));
							}
							else if (runLengthEncoded && (0 != (rawDataBytes % 2)))
							{
								undecodable = "run-length data with an odd number of bytes";
							}
							else if (numberOfPixels > PictureGraphic::MAX_PIXELS)
							{
								undecodable = "too many pixels: " + isobus::to_string(static_cast<int>(tempObject->get_actual_width())) + " x " + isobus::to_string(static_cast<int>(tempObject->get_actual_height()));
							}
							else
							{
								// The decoded picture has one byte per pixel. The unused bits at the end of a
								// line and the data after the last line are ignored (B.12.2).
								tempObject->set_format(static_cast<PictureGraphic::Format>(pictureFormat));
								tempObject->set_number_of_bytes_in_raw_data(rawDataBytes);
								const std::uint8_t bitsPerPixel = (PictureGraphic::Format::Monochrome == tempObject->get_format()) ? 1 : ((PictureGraphic::Format::FourBitColour == tempObject->get_format()) ? 4 : 8);
								const std::uint32_t pixelMask = (1U << bitsPerPixel) - 1U;
								std::vector<std::uint8_t> pixels;
								std::size_t lineAmountLeft = tempObject->get_actual_width();
								const auto decodeByte = [&](std::uint8_t value) {
									for (int shift = 8 - bitsPerPixel; (shift >= 0) && (pixels.size() < numberOfPixels); shift -= bitsPerPixel)
									{
										pixels.push_back(static_cast<std::uint8_t>((value >> shift) & pixelMask));
										lineAmountLeft--;

										if (0 == lineAmountLeft)
										{
											lineAmountLeft = tempObject->get_actual_width();
											break;
										}
									}
								};

								for (std::uint32_t i = 0; (i < rawDataBytes) && (pixels.size() < numberOfPixels); i += (runLengthEncoded ? 2 : 1))
								{
									if (runLengthEncoded)
									{
										for (std::uint_fast8_t j = 0; j < iopData[i]; j++)
										{
											decodeByte(iopData[i + 1]);
										}
									}
									else
									{
										decodeByte(iopData[i]);
									}
								}
								tempObject->set_raw_data(pixels.data(), static_cast<std::uint32_t>(pixels.size()));

								if (pixels.size() < numberOfPixels)
								{
									undecodable = "data for only " + isobus::to_string(static_cast<int>(pixels.size())) + " of " + isobus::to_string(static_cast<int>(numberOfPixels)) + " pixels";
								}
							}
							iopData += rawDataBytes;
							iopLength -= rawDataBytes;

							if (undecodable.empty() ||
							    tolerate(decodedID, decodedType, undecodable + "; the picture is not drawn"))
							{
								retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
							}
							else
							{
								LOG_ERROR("[WS]: Picture graphic " + isobus::to_string(static_cast<int>(decodedID)) + " has " + undecodable);
							}
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to deserialize picture graphic's pixel data. Object: " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse picture graphic object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::NumberVariable:
				{
					auto tempObject = std::make_shared<NumberVariable>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_value(get_little_endian_uint32(iopData, 3));
						iopLength -= 7;
						iopData += 7;
						retVal = true;
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse number variable object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::StringVariable:
				{
					auto tempObject = std::make_shared<StringVariable>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						const auto length = get_little_endian_uint16(iopData, 3);
						iopLength -= 5;
						iopData += 5;

						if (iopLength >= length)
						{
							std::string tempStringValue;
							tempStringValue.reserve(length);

							for (std::uint32_t i = 0; i < length; i++)
							{
								tempStringValue.push_back(static_cast<char>(iopData[0]));
								iopData++;
								iopLength--;
							}
							tempObject->set_value(tempStringValue);
							retVal = true;
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse string variable object raw data");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse string variable object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::FontAttributes:
				{
					auto tempObject = std::make_shared<FontAttributes>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_colour(iopData[3]);
						tempObject->set_size(static_cast<FontAttributes::FontSize>(iopData[4]));

						std::uint8_t fontType = iopData[5];

						if (!FontAttributes::get_is_size_valid(iopData[4], iopData[6]) &&
						    !tolerate(decodedID, decodedType, "undefined font size " + isobus::to_string(static_cast<int>(iopData[4])) + "; a defined size is used"))
						{
							LOG_ERROR("[WS]: Undefined font size %u", iopData[4]);
							break;
						}
						if (!FontAttributes::get_is_type_supported(fontType) &&
						    tolerate(decodedID, decodedType, "proprietary or reserved font type " + isobus::to_string(static_cast<int>(fontType)) + "; ISO 8859-1 is used"))
						{
							fontType = static_cast<std::uint8_t>(FontAttributes::FontType::ISO8859_1);
						}

						if (FontAttributes::get_is_type_supported(fontType))
						{
							tempObject->set_type(static_cast<FontAttributes::FontType>(fontType));
							tempObject->set_style(iopData[6]);

							const std::uint8_t numberOfMacrosToFollow = iopData[7];
							iopData += 8;
							iopLength -= 8;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Proprietary and reserved fonts are not supported, and will likely never be supported.");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse font attributes object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::LineAttributes:
				{
					auto tempObject = std::make_shared<LineAttributes>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);
						tempObject->set_width(iopData[4]);
						tempObject->set_line_art_bit_pattern(get_little_endian_uint16(iopData, 5));

						const std::uint8_t numberOfMacrosToFollow = iopData[7];
						iopData += 8;
						iopLength -= 8;

						retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse line attributes object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::FillAttributes:
				{
					auto tempObject = std::make_shared<FillAttributes>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						std::uint8_t fillType = iopData[3];
						if ((fillType > static_cast<std::uint8_t>(FillAttributes::FillType::FillWithPatternGivenByFillPatternAttribute)) &&
						    tolerate(decodedID, decodedType, "undefined fill type " + isobus::to_string(static_cast<int>(fillType)) + "; no fill is used"))
						{
							fillType = static_cast<std::uint8_t>(FillAttributes::FillType::NoFill);
						}

						if (fillType <= static_cast<std::uint8_t>(FillAttributes::FillType::FillWithPatternGivenByFillPatternAttribute))
						{
							tempObject->set_type(static_cast<FillAttributes::FillType>(fillType));
							tempObject->set_background_color(iopData[4]);
							tempObject->set_fill_pattern(get_little_endian_uint16(iopData, 5)); // Object ID for a picture graphic

							const std::uint8_t numberOfMacrosToFollow = iopData[7];
							iopData += 8;
							iopLength -= 8;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Fill attribute type is undefined for object " + isobus::to_string(static_cast<int>(decodedID)));
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse fill attributes object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::InputAttributes:
				{
					auto tempObject = std::make_shared<InputAttributes>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						if (iopData[3] <= static_cast<std::uint8_t>(InputAttributes::ValidationType::InvalidCharactersAreListed))
						{
							tempObject->set_validation_type(static_cast<InputAttributes::ValidationType>(get_masked_value(iopData[3], 0x01U)));
						}
						else
						{
							tempObject->set_validation_type(static_cast<InputAttributes::ValidationType>(get_masked_value(iopData[3], 0x01U)));
							LOG_WARNING("[WS]: Invalid input attributes validation type. Validation type must be < 2");
						}

						const std::uint8_t validationStringLength = iopData[4];
						iopData += 5;
						iopLength -= 5;

						if (iopLength > validationStringLength) // The number of macros follows the string
						{
							std::string tempValidationString;
							tempValidationString.reserve(validationStringLength);

							for (std::uint_fast16_t i = 0; i < validationStringLength; i++)
							{
								tempValidationString.push_back(static_cast<char>(iopData[i]));
							}
							iopData += validationStringLength;
							iopLength -= validationStringLength;

							tempObject->set_validation_string(tempValidationString);

							const std::uint8_t numberOfMacrosToFollow = iopData[0];
							iopData++;
							iopLength--;

							retVal = parse_object_macro_reference(tempObject, numberOfMacrosToFollow, iopData, iopLength);
						}
						else
						{
							LOG_ERROR("[WS]: Not enough IOP data to parse input attributes validation string");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse input attributes object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::ExtendedInputAttributes:
				{
					auto tempObject = std::make_shared<ExtendedInputAttributes>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						if (iopData[3] <= static_cast<std::uint8_t>(ExtendedInputAttributes::ValidationType::InvalidCharactersAreListed))
						{
							tempObject->set_validation_type(static_cast<ExtendedInputAttributes::ValidationType>(get_masked_value(iopData[3], 0x01U)));
						}
						else
						{
							tempObject->set_validation_type(static_cast<ExtendedInputAttributes::ValidationType>(get_masked_value(iopData[3], 0x01U)));
							LOG_WARNING("[WS]: Invalid extended input attributes validation type. Validation type must be < 2");
						}

						const std::uint8_t numberOfCodePlanesToFollow = iopData[4];
						if ((0 == numberOfCodePlanesToFollow) || (numberOfCodePlanesToFollow > 17))
							break;
						tempObject->set_number_of_code_planes(numberOfCodePlanesToFollow);
						iopData += 5;
						iopLength -= 5;
						retVal = true;
						std::array<bool, 17> seenPlanes{};
						for (std::uint8_t planeIndex = 0; planeIndex < numberOfCodePlanesToFollow; ++planeIndex)
						{
							if (iopLength < 2) { retVal = false; break; }
							const std::uint8_t plane = iopData[0];
							const std::uint8_t ranges = iopData[1];
							if ((plane > 16) || seenPlanes[plane] || (0 == ranges) ||
							    (iopLength < static_cast<std::uint32_t>(2 + ranges * 4)))
							{ retVal = false; break; }
							seenPlanes[plane] = true;
							iopData += 2; iopLength -= 2;
							for (std::uint16_t range = 0; range < ranges; ++range)
							{
								const auto first = get_little_endian_uint16(iopData, 0);
								const auto last = get_little_endian_uint16(iopData, 2);
								if (!tempObject->add_character_range(plane, first, last)) { retVal = false; break; }
								iopData += 4; iopLength -= 4;
							}
							if (!retVal) break;
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse extended input attributes object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

			case VirtualTerminalObjectType::ColourMap:
				{
					auto tempObject = std::make_shared<ColourMap>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						auto numberOfIndexes = get_little_endian_uint16(iopData, 3);
						if ((2 == numberOfIndexes) ||
						    (16 == numberOfIndexes) ||
						    (256 == numberOfIndexes))
						{
							if (iopLength < static_cast<std::uint32_t>(5 + numberOfIndexes))
							{
								LOG_ERROR("[WS]: Not enough IOP data for colour map indexes");
								break;
							}
							tempObject->set_number_of_colour_indexes(numberOfIndexes);

							for (std::uint_fast16_t i = 0; i < numberOfIndexes; i++)
							{
								tempObject->set_colour_map_index(static_cast<std::uint8_t>(i), iopData[5 + i]);
							}

							iopData += 5 + tempObject->get_number_of_colour_indexes();
							iopLength -= 5 + tempObject->get_number_of_colour_indexes();

							retVal = true;
						}
						else
						{
							LOG_ERROR("[WS]: Colour map with invalid number of indexes: %d", numberOfIndexes);
							// Its length is still known: skip it. References to it stay unresolved,
							// so the Working Set keeps the default colours.
							if ((iopLength >= static_cast<std::uint32_t>(5 + numberOfIndexes)) &&
							    tolerate(decodedID, decodedType, "colour map with " + isobus::to_string(static_cast<int>(numberOfIndexes)) + " indexes (2, 16 or 256 allowed); ignored"))
							{
								iopData += 5 + numberOfIndexes;
								iopLength -= 5 + numberOfIndexes;
								retVal = true; // Parsed past it, but not added to the object tree.
								break;
							}
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse colour map object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

			case VirtualTerminalObjectType::ColourPalette:
				{
					auto object = std::make_shared<ColourPalette>();
					if (iopLength >= 6)
					{
						const auto count = get_little_endian_uint16(iopData, 4);
						const std::uint32_t length = 6U + static_cast<std::uint32_t>(count) * 4U;
						if ((0 == iopData[3]) && (count <= 256) && (iopLength >= length))
						{
							object->set_id(decodedID);
							for (std::uint16_t index = 0; index < count; ++index)
							{
								const auto offset = 6U + index * 4U;
								object->set_colour(index, VTColourVector(iopData[offset + 2] / 255.0F,
								                                             iopData[offset + 1] / 255.0F,
								                                             iopData[offset] / 255.0F,
								                                             iopData[offset + 3] / 255.0F));
							}
							iopData += length; iopLength -= length;
							retVal = add_or_replace_object(object);
						}
					}
				}
				break;

			case VirtualTerminalObjectType::GraphicData:
				{
					auto object = std::make_shared<GraphicData>();
					if (iopLength >= object->get_minumum_object_length() && (0 == iopData[3]))
					{
						const std::uint32_t count = get_little_endian_uint32(iopData, 4);
						if (count <= (iopLength - 8U))
						{
							object->set_id(decodedID);
							object->set_raw_data(std::vector<std::uint8_t>(iopData + 8, iopData + 8 + count));
							iopData += 8U + count; iopLength -= 8U + count;
							retVal = add_or_replace_object(object);
						}
					}
				}
				break;

			case VirtualTerminalObjectType::WorkingSetSpecialControls:
				{
					auto object = std::make_shared<WorkingSetSpecialControls>();
					if (iopLength >= object->get_minumum_object_length())
					{
						const auto bytes = get_little_endian_uint16(iopData, 3);
						const std::uint32_t length = 5U + bytes;
						const auto count = iopData[9];
						if ((bytes >= 5) && (length <= iopLength) &&
						    (static_cast<std::uint32_t>(5U + count * 4U) <= bytes))
						{
							// Only one per pool; the same object may be sent again in an update (C.2.6),
							// which is parsed apart, but not twice in the same transfer.
							if ((NULL_OBJECT_ID != specialControlsID) &&
							    ((decodedID != specialControlsID) || (nullptr != get_object_by_id(decodedID)))) break;
							specialControlsID = decodedID;
							object->set_id(decodedID); object->set_number_of_bytes(bytes);
							object->set_colour_map(get_little_endian_uint16(iopData, 5));
							object->set_colour_palette(get_little_endian_uint16(iopData, 7));
							for (std::uint16_t index = 0; index < count; ++index)
							{
								const auto offset = 10U + index * 4U;
								object->add_language_pair({{static_cast<char>(iopData[offset]), static_cast<char>(iopData[offset + 1])},
								                           {static_cast<char>(iopData[offset + 2]), static_cast<char>(iopData[offset + 3])}});
							}
							iopData += length; iopLength -= length;
							retVal = add_or_replace_object(object);
						}
					}
				}
				break;

			case VirtualTerminalObjectType::ScaledGraphic:
				{
					auto object = std::make_shared<ScaledGraphic>();
					if (iopLength >= object->get_minumum_object_length())
					{
						object->set_id(decodedID); object->set_width(get_little_endian_uint16(iopData, 3));
						object->set_height(get_little_endian_uint16(iopData, 5));
						const bool attributesValid = object->set_scale_type(iopData[7]) && object->set_options(iopData[8]);
						object->set_value(get_little_endian_uint16(iopData, 9));
						const auto macroCount = iopData[11];
						iopData += 12; iopLength -= 12;
						if (attributesValid && parse_object_macro_reference(object, macroCount, iopData, iopLength)) retVal = add_or_replace_object(object);
					}
				}
				break;

				case VirtualTerminalObjectType::ObjectLabelRefrenceList:
				{
					auto object = std::make_shared<ObjectLabelReferenceList>();
					if (iopLength >= object->get_minumum_object_length())
					{
						const auto count = get_little_endian_uint16(iopData, 3);
						const std::uint32_t length = 5U + static_cast<std::uint32_t>(count) * 7U;
						if (iopLength >= length)
						{
							object->set_id(decodedID); retVal = true;
							for (std::uint32_t index = 0; retVal && index < count; ++index)
							{
								const auto offset = 5U + index * 7U;
								retVal = object->add_label({get_little_endian_uint16(iopData, offset), get_little_endian_uint16(iopData, offset + 2), iopData[offset + 4], get_little_endian_uint16(iopData, offset + 5)});
							}
							if (retVal) {
								for (const auto &entry : vtObjectTree)
									if (entry.second && entry.second->get_object_type() == VirtualTerminalObjectType::ObjectLabelRefrenceList && entry.first != decodedID) { retVal = false; break; }
							}
							if (retVal) { iopData += length; iopLength -= length; retVal = add_or_replace_object(object); }
						}
					}
				}
				break;

				case VirtualTerminalObjectType::ObjectPointer:
				{
					auto tempObject = std::make_shared<ObjectPointer>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_value(get_little_endian_uint16(iopData, 3));
						iopLength -= 5;
						iopData += 5;
						retVal = true;
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse object pointer object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::ExternalObjectDefinition:
				{
					auto object = std::make_shared<ExternalObjectDefinition>();
					if (iopLength >= 13)
					{
						const std::uint8_t count = iopData[12];
						if ((iopData[3] <= 1) && (iopLength >= static_cast<std::uint32_t>(13 + count * 2)))
						{
							object->set_id(decodedID); object->set_enabled(0 != iopData[3]);
							object->set_name(static_cast<std::uint64_t>(get_little_endian_uint32(iopData, 4)) |
							                 (static_cast<std::uint64_t>(get_little_endian_uint32(iopData, 8)) << 32));
							for (std::uint16_t index = 0; index < count; ++index)
								object->add_object(get_little_endian_uint16(iopData, 13 + index * 2));
							iopData += 13 + count * 2; iopLength -= 13 + count * 2;
							retVal = add_or_replace_object(object);
						}
					}
				}
				break;

				case VirtualTerminalObjectType::ExternalReferenceNAME:
				{
					auto object = std::make_shared<ExternalReferenceNAME>();
					if ((iopLength >= 12) && (iopData[3] <= 1))
					{
						object->set_id(decodedID); object->set_enabled(0 != iopData[3]);
						object->set_name(static_cast<std::uint64_t>(get_little_endian_uint32(iopData, 4)) |
						                 (static_cast<std::uint64_t>(get_little_endian_uint32(iopData, 8)) << 32));
						iopData += 12; iopLength -= 12;
						retVal = add_or_replace_object(object);
					}
				}
				break;

				case VirtualTerminalObjectType::ExternalObjectPointer:
				{
					auto object = std::make_shared<ExternalObjectPointer>();
					if (iopLength >= 9)
					{
						object->set_id(decodedID);
						object->set_default_object_id(get_little_endian_uint16(iopData, 3));
						object->set_external_reference_name_id(get_little_endian_uint16(iopData, 5));
						object->set_external_object_id(get_little_endian_uint16(iopData, 7));
						iopData += 9; iopLength -= 9;
						retVal = add_or_replace_object(object);
					}
				}
				break;

				case VirtualTerminalObjectType::Macro:
				{
					auto tempObject = std::make_shared<Macro>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						auto numberBytesToFollow = get_little_endian_uint16(iopData, 3);
						std::uint16_t numberBytesProcessed = 0;
						iopLength -= 5;
						iopData += 5;
						std::uint8_t *const macroEnd = iopData + numberBytesToFollow;
						const std::uint32_t lengthAfterMacro = iopLength - numberBytesToFollow;

						if (iopLength >= numberBytesToFollow)
						{
							retVal = true;

							while (numberBytesProcessed < numberBytesToFollow)
							{
								auto commandLength = 8;
								const std::uint32_t bytesLeft = numberBytesToFollow - numberBytesProcessed;
								std::uint32_t bytesNeeded = 8;

								if (static_cast<std::uint8_t>(Macro::Command::ChangeChildPosition) == iopData[0])
								{
									bytesNeeded = 9;
								}
								else if (static_cast<std::uint8_t>(Macro::Command::ChangeStringValue) == iopData[0])
								{
									bytesNeeded = (bytesLeft >= 5) ? (5U + get_little_endian_uint16(iopData, 3)) : 5U;
								}

								if (bytesNeeded > bytesLeft)
								{
									LOG_ERROR("[WS]: Macro object %u has an incomplete command", decodedID);
									retVal = false;
									break;
								}
								switch (static_cast<Macro::Command>(iopData[0]))
								{
									case Macro::Command::ChangeChildPosition:
										// special case: 9 bytes
										retVal = tempObject->add_command_packet({
										  iopData[0],
										  iopData[1],
										  iopData[2],
										  iopData[3],
										  iopData[4],
										  iopData[5],
										  iopData[6],
										  iopData[7],
										  iopData[8],
										});
										commandLength = 9;
										break;
									case Macro::Command::GraphicsContextCommand:
										// FIXME
										break;
									case Macro::Command::ChangeStringValue:
									{
										// Change string value has variable length
										std::vector<std::uint8_t> command;
										auto stringLength = get_little_endian_uint16(iopData, 3);
										for (int i = 0; i < (stringLength + 5); i++)
										{
											command.push_back(iopData[i]);
										}
										retVal = tempObject->add_command_packet(command);
										commandLength = 5 + stringLength;
										break;
									}
									default:
										// all other macro commands are 8 byte long
										retVal = tempObject->add_command_packet({
										  iopData[0],
										  iopData[1],
										  iopData[2],
										  iopData[3],
										  iopData[4],
										  iopData[5],
										  iopData[6],
										  iopData[7],
										});
										commandLength = 8;
										break;
								}
								iopLength -= commandLength;
								iopData += commandLength;
								numberBytesProcessed += commandLength;

								if (!retVal)
								{
									LOG_ERROR("[WS]: Macro object %u cannot be parsed because a command packet could not be added.", decodedID);
									break;
								}
							}

							if (retVal)
							{
								retVal = tempObject->get_are_command_packets_valid();

								if (!retVal)
								{
									LOG_ERROR("[WS]: Macro object %u contains malformed commands", decodedID);
								}
							}

							// Its length is known: keep it without commands (it does nothing when
							// triggered) and continue right after it.
							if (!retVal &&
							    tolerate(decodedID, decodedType, "macro with invalid or malformed commands; it runs no command"))
							{
								while (tempObject->get_number_of_commands() > 0)
								{
									(void)tempObject->remove_command_packet(0);
								}
								iopData = macroEnd;
								iopLength = lengthAfterMacro;
								retVal = true;
							}
						}
						else
						{
							LOG_ERROR("[WS]: Macro object %u cannot be parsed because there is not enough IOP data left", decodedID);
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse macro object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AuxiliaryFunctionType1:
				{
					auto tempObject = std::make_shared<AuxiliaryFunctionType1>();

					LOG_WARNING("[WS]: Deserializing an Aux function type 1 object. This object is parsed and validated but NOT utilized by version 3 or later VTs in making Auxiliary Control Assignments.");

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);

						if (iopData[4] <= 2)
						{
							tempObject->set_function_type(static_cast<AuxiliaryFunctionType1::FunctionType>(iopData[4]));

							const std::uint8_t numberOfObjectsToFollow = iopData[5];
							const std::uint32_t numberOfBytesToFollow = numberOfObjectsToFollow * 6;
							iopData += 6;
							iopLength -= 6;

							if (iopLength >= numberOfBytesToFollow)
							{
								for (std::uint_fast8_t i = 0; i < numberOfObjectsToFollow; i++)
								{
									const auto objectID = get_little_endian_uint16(iopData, 0);
									const auto xPosition = get_little_endian_uint16(iopData, 2);
									const auto yPosition = get_little_endian_uint16(iopData, 4);

									tempObject->add_child(objectID, xPosition, yPosition);
									iopData += 6;
									iopLength -= 6;
								}
								retVal = true;
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary function type 1 object's children.");
							}
						}
						else
						{
							LOG_ERROR("[WS]: Auxiliary function type 1 object with ID %u has an invalid function type. The function type must be 2 or less.", decodedID);
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary function type 1 object.");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AuxiliaryInputType1:
				{
					auto tempObject = std::make_shared<AuxiliaryInputType1>();

					LOG_WARNING("[WS]: Deserializing an Aux input type 1 object. This object is parsed and validated but NOT utilized by version 3 or later VTs in making Auxiliary Control Assignments.");

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);

						if (iopData[4] <= 2)
						{
							tempObject->set_function_type(static_cast<AuxiliaryInputType1::FunctionType>(iopData[4]));

							if (iopData[5] <= 250)
							{
								tempObject->set_input_id(iopData[5]);

								const std::uint8_t numberOfObjectsToFollow = iopData[6];
								const std::uint32_t numberOfBytesToFollow = numberOfObjectsToFollow * 6;
								iopData += 7;
								iopLength -= 7;

								if (iopLength >= numberOfBytesToFollow)
								{
									for (std::uint_fast8_t i = 0; i < numberOfObjectsToFollow; i++)
									{
										const auto objectID = get_little_endian_uint16(iopData, 0);
										const auto xPosition = get_little_endian_uint16(iopData, 2);
										const auto yPosition = get_little_endian_uint16(iopData, 4);

										tempObject->add_child(objectID, xPosition, yPosition);
										iopData += 6;
										iopLength -= 6;
									}
									retVal = true;
								}
								else
								{
									LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary function type 2 object's children.");
								}
							}
							else
							{
								LOG_ERROR("[WS]: Auxiliary input type 1 object %u has an invalid input ID. Input ID must be 250 or less, but was decoded as %u", decodedID, iopData[5]);
							}
						}
						else
						{
							LOG_ERROR("[WS]: Auxiliary input type 1 object %u has an invalid function type. Function type must be 2 or less.");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary input type 1 object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AuxiliaryFunctionType2:
				{
					auto tempObject = std::make_shared<AuxiliaryFunctionType2>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);

						const auto functionType = get_masked_value(iopData[4], 0x1FU);

						if (functionType >= static_cast<std::uint8_t>(AuxiliaryFunctionType2::FunctionType::ReservedRangeStart))
						{
							LOG_ERROR("[WS]: Auxiliary function type 2 with object ID %u has a reserved function type.", decodedID);
						}
						else if (functionType == static_cast<std::uint8_t>(AuxiliaryFunctionType2::FunctionType::ReservedRangeEnd))
						{
							LOG_ERROR("[WS]: Auxiliary function type 2 with object ID %u is using the remove assignment command function type, which is not allowed.", decodedID);
						}
						else
						{
							tempObject->set_function_type(static_cast<AuxiliaryFunctionType2::FunctionType>(functionType));
							tempObject->set_function_attribute(AuxiliaryFunctionType2::CriticalControl, is_bit_set(iopData[4], 0x20U));
							tempObject->set_function_attribute(AuxiliaryFunctionType2::AssignmentRestriction, is_bit_set(iopData[4], 0x40U));
							tempObject->set_function_attribute(AuxiliaryFunctionType2::SingleAssignment, is_bit_set(iopData[4], 0x80U));

							const std::uint8_t numberOfObjectsToFollow = iopData[5];
							const std::uint32_t numberOfBytesToFollow = numberOfObjectsToFollow * 6;
							iopData += 6;
							iopLength -= 6;

							if (iopLength >= numberOfBytesToFollow)
							{
								for (std::uint_fast8_t i = 0; i < numberOfObjectsToFollow; i++)
								{
									const auto objectID = get_little_endian_uint16(iopData, 0);
									const auto xPosition = get_little_endian_uint16(iopData, 2);
									const auto yPosition = get_little_endian_uint16(iopData, 4);

									tempObject->add_child(objectID, xPosition, yPosition);
									iopData += 6;
									iopLength -= 6;
								}
								retVal = true;
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary function type 2 object's children.");
							}
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary function type 2 object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AuxiliaryInputType2:
				{
					auto tempObject = std::make_shared<AuxiliaryInputType2>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);
						tempObject->set_background_color(iopData[3]);

						const auto functionType = get_masked_value(iopData[4], 0x1FU);

						if (functionType >= static_cast<std::uint8_t>(AuxiliaryFunctionType2::FunctionType::ReservedRangeStart))
						{
							LOG_ERROR("[WS]: Auxiliary input type 2 with object ID %u has a reserved function type.", decodedID);
						}
						else if (functionType == static_cast<std::uint8_t>(AuxiliaryFunctionType2::FunctionType::ReservedRangeEnd))
						{
							LOG_ERROR("[WS]: Auxiliary input type 2 with object ID %u is using the remove assignment command function type, which is not allowed.", decodedID);
						}
						else
						{
							tempObject->set_function_type(static_cast<AuxiliaryFunctionType2::FunctionType>(functionType));
							tempObject->set_function_attribute(AuxiliaryInputType2::CriticalControl, is_bit_set(iopData[4], 0x20U));
							tempObject->set_function_attribute(AuxiliaryInputType2::SingleAssignment, is_bit_set(iopData[4], 0x80U));

							if (is_bit_set(iopData[4], 0x40U))
							{
								LOG_WARNING("[WS]: Auxiliary input type 2 with object ID %u is using the assignment restriction attribute, which is reserved and should be zero.", decodedID);
							}

							const std::uint8_t numberOfObjectsToFollow = iopData[5];
							const std::uint32_t numberOfBytesToFollow = numberOfObjectsToFollow * 6;
							iopData += 6;
							iopLength -= 6;

							if (iopLength >= numberOfBytesToFollow)
							{
								for (std::uint_fast8_t i = 0; i < numberOfObjectsToFollow; i++)
								{
									const auto objectID = get_little_endian_uint16(iopData, 0);
									const auto xPosition = get_little_endian_uint16(iopData, 2);
									const auto yPosition = get_little_endian_uint16(iopData, 4);
									tempObject->add_child(objectID, xPosition, yPosition);
									iopData += 6;
									iopLength -= 6;
								}
								retVal = true;
							}
							else
							{
								LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary input type 2 object's children.");
							}
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary input type 2 object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				case VirtualTerminalObjectType::AuxiliaryControlDesignatorType2:
				{
					auto tempObject = std::make_shared<AuxiliaryControlDesignatorType2>();

					if (iopLength >= tempObject->get_minumum_object_length())
					{
						tempObject->set_id(decodedID);

						if (iopData[3] <= 3)
						{
							tempObject->set_pointer_type(iopData[3]);
							tempObject->set_auxiliary_object_id(get_little_endian_uint16(iopData, 4));
							iopData += 6;
							iopLength -= 6;
							retVal = true;
						}
						else
						{
							LOG_ERROR("[WS]: Auxiliary control designator type 2 object %u  has an invalid pointer type. Pointer type must be 3 or less.");
						}
					}
					else
					{
						LOG_ERROR("[WS]: Not enough IOP data to parse auxiliary control designator type 2 object");
					}

					if (retVal)
					{
						retVal = add_or_replace_object(tempObject);
					}
				}
				break;

				default:
				{
					LOG_ERROR("[WS]: Unsupported Object (Type: %d)", decodedType);
				}
				break;
			}

			if (!retVal)
			{
				set_object_pool_faulting_object_id(decodedID);
			}
		}
		return retVal;
	}

	std::shared_ptr<VTObject> VirtualTerminalWorkingSetBase::get_object_by_id(std::uint16_t objectID)
	{
		const auto object = vtObjectTree.find(objectID);
		return object == vtObjectTree.end() ? nullptr : object->second;
	}

	std::shared_ptr<VTObject> VirtualTerminalWorkingSetBase::get_working_set_object()
	{
		return get_object_by_id(workingSetID);
	}

	std::vector<std::string> VirtualTerminalWorkingSetBase::get_supported_languages()
	{
		std::vector<std::string> retVal;
		const auto isLetter = [](char character) {
			return ((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z'));
		};
		const auto controls = get_object_by_id(specialControlsID);

		if ((nullptr != controls) && (VirtualTerminalObjectType::WorkingSetSpecialControls == controls->get_object_type()))
		{
			for (const auto &pair : std::static_pointer_cast<WorkingSetSpecialControls>(controls)->get_language_pairs())
			{
				std::string code(pair.language.begin(), pair.language.end());
				if (isLetter(pair.country[0]) && isLetter(pair.country[1]))
				{
					code += "-" + std::string(pair.country.begin(), pair.country.end());
				}
				retVal.push_back(code);
			}
		}

		const auto workingSet = get_working_set_object();
		if (retVal.empty() && (nullptr != workingSet) && (VirtualTerminalObjectType::WorkingSet == workingSet->get_object_type()))
		{
			retVal = std::static_pointer_cast<WorkingSet>(workingSet)->get_language_codes();
		}
		return retVal;
	}

	bool VirtualTerminalWorkingSetBase::get_object_id_exists(std::uint16_t objectID)
	{
		bool retVal;

		if (vtObjectTree.find(objectID) == vtObjectTree.end())
		{
			retVal = false;
		}
		else
		{
			retVal = nullptr != vtObjectTree[objectID];
		}
		return retVal;
	}

	EventID VirtualTerminalWorkingSetBase::get_event_from_byte(std::uint8_t eventByte)
	{
		EventID retVal = EventID::Reserved;

		switch (eventByte)
		{
			case static_cast<std::uint8_t>(EventID::OnActivate):
			case static_cast<std::uint8_t>(EventID::OnDeactivate):
			case static_cast<std::uint8_t>(EventID::OnShow):
			case static_cast<std::uint8_t>(EventID::OnHide):
			case static_cast<std::uint8_t>(EventID::OnEnable):
			case static_cast<std::uint8_t>(EventID::OnDisable):
			case static_cast<std::uint8_t>(EventID::OnChangeActiveMask):
			case static_cast<std::uint8_t>(EventID::OnChangeSoftKeyMask):
			case static_cast<std::uint8_t>(EventID::OnChangeAttribute):
			case static_cast<std::uint8_t>(EventID::OnChangeBackgroundColour):
			case static_cast<std::uint8_t>(EventID::ChangeFontAttributes):
			case static_cast<std::uint8_t>(EventID::ChangeLineAttributes):
			case static_cast<std::uint8_t>(EventID::ChangeFillAttributes):
			case static_cast<std::uint8_t>(EventID::ChangeChildLocation):
			case static_cast<std::uint8_t>(EventID::OnChangeSize):
			case static_cast<std::uint8_t>(EventID::OnChangeValue):
			case static_cast<std::uint8_t>(EventID::OnChangePriority):
			case static_cast<std::uint8_t>(EventID::OnChangeEndpoint):
			case static_cast<std::uint8_t>(EventID::OnInputFieldSelection):
			case static_cast<std::uint8_t>(EventID::OnInputFieldDeselection):
			case static_cast<std::uint8_t>(EventID::OnESC):
			case static_cast<std::uint8_t>(EventID::OnEntryOfAValue):
			case static_cast<std::uint8_t>(EventID::OnEntryOfANewValue):
			case static_cast<std::uint8_t>(EventID::OnKeyPress):
			case static_cast<std::uint8_t>(EventID::OnKeyRelease):
			case static_cast<std::uint8_t>(EventID::OnChangeChildPosition):
			case static_cast<std::uint8_t>(EventID::OnPointingEventPress):
			case static_cast<std::uint8_t>(EventID::OnPointingEventRelease):
			{
				retVal = static_cast<EventID>(eventByte);
				break;
			}

			default:
			{
				break;
			}
		}
		return retVal;
	}

	bool VirtualTerminalWorkingSetBase::parse_iop_into_objects(std::uint8_t *iopData, std::uint32_t iopLength)
	{
		std::uint32_t remainingLength = iopLength;
		std::uint8_t *currentIopPointer = iopData;
		bool retVal = true;
		{
			const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
			faultingObjectID = NULL_OBJECT_ID;
			faultingObjectType = 0xFF;
		}
		parsedObjectIDs.clear();

		if (iopLength > 0)
		{
			while (remainingLength > 0)
			{
				// Capture the header before parse_next_object can partially advance it.
				const auto objectID = remainingLength >= 2 ? get_little_endian_uint16(currentIopPointer, 0) : NULL_OBJECT_ID;
				const auto objectType = remainingLength >= 3 ? currentIopPointer[2] : 0xFF;
				const std::size_t objectOffset = static_cast<std::size_t>(currentIopPointer - iopData);

				// ISO 11783-6 C.2.2 b) allows a single packet with one whole object. The bytes of the
				// frame that the object does not use are padding (FF), not a truncated object.
				constexpr std::uint32_t SINGLE_PACKET_RECORDS_LENGTH = 7;
				if ((SINGLE_PACKET_RECORDS_LENGTH == iopLength) && (objectOffset > 0) &&
				    std::all_of(currentIopPointer, currentIopPointer + remainingLength, [](std::uint8_t value) { return 0xFF == value; }))
				{
					break;
				}
				if (!parse_next_object(currentIopPointer, remainingLength))
				{
					{
						const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
						faultingObjectID = objectID;
						faultingObjectType = objectType;
					}
					LOG_ERROR("[WS]: Parsing object pool failed.");
					retVal = false;
					break;
				}
				objectRecords[objectID] = { currentIopFile, objectOffset, static_cast<std::size_t>(currentIopPointer - iopData) - objectOffset };
			}
		}
		else
		{
			retVal = false;
		}
		if (retVal)
		{
			apply_working_set_special_controls();
		}
		return retVal;
	}

	void VirtualTerminalWorkingSetBase::apply_working_set_special_controls()
	{
		const auto object = get_object_by_id(specialControlsID);
		if ((nullptr != object) && (VirtualTerminalObjectType::WorkingSetSpecialControls == object->get_object_type()))
		{
			auto controls = std::static_pointer_cast<WorkingSetSpecialControls>(object);
			if (controls->get_is_valid(vtObjectTree))
			{
				select_colour_map(controls->get_colour_map());
				select_colour_palette(controls->get_colour_palette());
			}
		}
	}

	void VirtualTerminalWorkingSetBase::take_parse_issues(VirtualTerminalWorkingSetBase &received)
	{
		auto receivedIssues = received.get_parse_issues();
		const std::lock_guard<std::mutex> lock(parseIssuesMutex);
		parseIssues.erase(std::remove_if(parseIssues.begin(), parseIssues.end(), [&received](const ParseIssue &issue) {
			                  return received.vtObjectTree.end() != received.vtObjectTree.find(issue.objectID);
		                  }),
		                  parseIssues.end());
		parseIssues.insert(parseIssues.end(), receivedIssues.begin(), receivedIssues.end());
	}

	void VirtualTerminalWorkingSetBase::set_object_pool_faulting_object_id(std::uint16_t value)
	{
		const std::lock_guard<std::mutex> lock(managedWorkingSetMutex);
		faultingObjectID = value;
	}

	bool VirtualTerminalWorkingSetBase::parse_object_macro_reference(
	  std::shared_ptr<VTObject> object,
	  const std::uint8_t numberOfMacrosToFollow,
	  std::uint8_t *&iopData,
	  std::uint32_t &iopLength) const
	{
		if (iopLength < (numberOfMacrosToFollow * 2))
		{
			LOG_ERROR("[WS]: Not enough IOP data to parse working set macros for object " + isobus::to_string(object->get_id()));
			return false;
		}

		for (std::uint_fast8_t i = 0; i < numberOfMacrosToFollow; i++)
		{
			// If the first byte is 255, then more bytes are used! 4.6.22.3
			if (iopData[0] == static_cast<std::uint8_t>(EventID::UseExtendedMacroReference))
			{
				// An extended reference occupies two of the two-byte groupings
				// counted by Number of Macros to Follow (ISO 11783-6 4.6.22.3).
				if ((i + 1 >= numberOfMacrosToFollow) || (iopLength < 4))
				{
					LOG_ERROR("[WS]: Not enough IOP data to parse extended macro reference #%u for object %s", i, isobus::to_string(static_cast<int>(object->get_id())).c_str());
					return false;
				}

				auto macroID = static_cast<std::uint16_t>(static_cast<std::uint16_t>(iopData[1]) | (static_cast<std::uint16_t>(iopData[3]) << 8));
				auto eventID = get_event_from_byte(iopData[2]);
				if (EventID::Reserved != eventID)
				{
					object->add_macro({ eventID, macroID });
				}
				else
				{
					LOG_ERROR("[WS]: Macro with ID %u which is listed as part of object %u has an "
					          "invalid or unsupported event ID: %u",
					          macroID,
					          object->get_id(),
					          iopData[2]);
					if (!tolerate(object->get_id(), object->get_object_type(), "macro " + isobus::to_string(static_cast<int>(macroID)) + " with an undefined event " + isobus::to_string(static_cast<int>(iopData[2])) + "; reference ignored"))
					{
						return false;
					}
				}
				iopLength -= 4;
				iopData += 4;
				++i;
			}
			else
			{
				if (iopLength < 2)
				{
					LOG_ERROR("[WS]: Not enough IOP data to parse macro reference #%u for object %s", i, isobus::to_string(static_cast<int>(object->get_id())).c_str());
					return false;
				}

				if (EventID::Reserved != get_event_from_byte(iopData[0]))
				{
					object->add_macro({ get_event_from_byte(iopData[0]), iopData[1] });
				}
				else
				{
					LOG_ERROR("[WS]: Macro with ID %u which is listed as part of object %u has an "
					          "invalid or unsupported event ID: %u",
					          iopData[1],
					          object->get_id(),
					          iopData[0]);
					if (!tolerate(object->get_id(), object->get_object_type(), "macro " + isobus::to_string(static_cast<int>(iopData[1])) + " with an undefined event " + isobus::to_string(static_cast<int>(iopData[0])) + "; reference ignored"))
					{
						return false;
					}
				}
				iopLength -= 2;
				iopData += 2;
			}
		}
		return true;
	}
} // namespace isobus
