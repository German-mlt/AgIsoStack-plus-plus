//================================================================================================
/// @file isobus_virtual_terminal_object_pool_export.cpp
///
/// @brief Writes the object pool in use back as raw records, with the current values of its objects
/// (ISO 11783-6 E.4: a stored version holds the objects as they are).
/// @details The record that the client sent is the base: only what changed since then is replaced, so an
/// untouched pool comes out byte by byte as it was received.
//================================================================================================
#include "isobus/isobus/isobus_virtual_terminal_server_managed_working_set.hpp"

#include <algorithm>
#include <cstring>
#include <tuple>

namespace isobus
{
	/// @brief Where an attribute is inside the record of its object (ISO 11783-6 Annex B)
	struct AttributeLocation
	{
		std::uint8_t attributeID; ///< The AID
		std::uint8_t offset; ///< First byte in the record
		std::uint8_t length; ///< Length in bytes
	};

	/// @brief The attributes that commands, macros or the operator can change, and that are at a fixed position
	/// @param[in] type The type of the object
	/// @returns The location of the attributes
	static std::vector<AttributeLocation> get_attribute_locations(VirtualTerminalObjectType type)
	{
		switch (type)
		{
			case VirtualTerminalObjectType::WorkingSet:
				return { { 1, 3, 1 }, { 2, 4, 1 }, { 3, 5, 2 } };
			case VirtualTerminalObjectType::DataMask:
				return { { 1, 3, 1 }, { 2, 4, 2 } };
			case VirtualTerminalObjectType::AlarmMask:
				return { { 1, 3, 1 }, { 2, 4, 2 }, { 3, 6, 1 }, { 4, 7, 1 } };
			case VirtualTerminalObjectType::Container:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 } };
			case VirtualTerminalObjectType::WindowMask:
				return { { 1, 6, 1 }, { 2, 7, 1 }, { 3, 8, 2 } };
			case VirtualTerminalObjectType::SoftKeyMask:
				return { { 1, 3, 1 } };
			case VirtualTerminalObjectType::Key:
				return { { 1, 3, 1 }, { 2, 4, 1 } };
			case VirtualTerminalObjectType::KeyGroup:
				return { { 1, 3, 1 }, { 2, 4, 2 } };
			case VirtualTerminalObjectType::Button:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 1 }, { 5, 9, 1 }, { 6, 10, 1 } };
			case VirtualTerminalObjectType::InputBoolean:
				return { { 1, 3, 1 }, { 2, 4, 2 }, { 3, 6, 2 }, { 4, 8, 2 }, { 5, 10, 1 }, { 6, 11, 1 } };
			case VirtualTerminalObjectType::InputString:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 2 }, { 5, 10, 2 }, { 6, 12, 1 }, { 7, 13, 2 }, { 8, 15, 1 } };
			case VirtualTerminalObjectType::InputNumber:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 2 }, { 5, 10, 1 }, { 6, 11, 2 }, { 14, 13, 4 }, { 7, 17, 4 }, { 8, 21, 4 }, { 9, 25, 4 }, { 10, 29, 4 }, { 11, 33, 1 }, { 12, 34, 1 }, { 13, 35, 1 }, { 15, 36, 1 } };
			case VirtualTerminalObjectType::InputList:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 }, { 5, 11, 1 } };
			case VirtualTerminalObjectType::OutputString:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 2 }, { 5, 10, 1 }, { 6, 11, 2 }, { 7, 13, 1 } };
			case VirtualTerminalObjectType::OutputNumber:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 2 }, { 5, 10, 1 }, { 6, 11, 2 }, { 12, 13, 4 }, { 7, 17, 4 }, { 8, 21, 4 }, { 9, 25, 1 }, { 10, 26, 1 }, { 11, 27, 1 } };
			case VirtualTerminalObjectType::OutputList:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 } };
			case VirtualTerminalObjectType::OutputLine:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 } };
			case VirtualTerminalObjectType::OutputRectangle:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 }, { 5, 10, 2 } };
			case VirtualTerminalObjectType::OutputEllipse:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 }, { 5, 10, 1 }, { 6, 11, 1 }, { 7, 12, 2 } };
			case VirtualTerminalObjectType::OutputPolygon:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 2 }, { 5, 11, 1 } };
			case VirtualTerminalObjectType::OutputMeter:
				return { { 1, 3, 2 }, { 2, 5, 1 }, { 3, 6, 1 }, { 4, 7, 1 }, { 5, 8, 1 }, { 6, 9, 1 }, { 7, 10, 1 }, { 8, 11, 1 }, { 9, 12, 2 }, { 10, 14, 2 }, { 11, 16, 2 }, { 12, 18, 2 } };
			case VirtualTerminalObjectType::OutputLinearBarGraph:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 1 }, { 5, 9, 1 }, { 6, 10, 1 }, { 7, 11, 2 }, { 8, 13, 2 }, { 9, 15, 2 }, { 12, 17, 2 }, { 10, 19, 2 }, { 11, 21, 2 } };
			case VirtualTerminalObjectType::OutputArchedBarGraph:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 1 }, { 5, 9, 1 }, { 6, 10, 1 }, { 7, 11, 1 }, { 8, 12, 2 }, { 9, 14, 2 }, { 10, 16, 2 }, { 11, 18, 2 }, { 14, 20, 2 }, { 12, 22, 2 }, { 13, 24, 2 } };
			case VirtualTerminalObjectType::Animation:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 }, { 4, 9, 1 }, { 5, 10, 1 }, { 6, 11, 1 }, { 7, 12, 1 }, { 8, 13, 1 }, { 9, 14, 1 } };
			case VirtualTerminalObjectType::PictureGraphic:
				return { { 1, 3, 2 }, { 2, 10, 1 }, { 3, 11, 1 } };
			case VirtualTerminalObjectType::ScaledGraphic:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 1 }, { 4, 8, 1 }, { 5, 9, 2 } };
			case VirtualTerminalObjectType::NumberVariable:
				return { { 1, 3, 4 } };
			case VirtualTerminalObjectType::FontAttributes:
				return { { 1, 3, 1 }, { 2, 4, 1 }, { 3, 5, 1 }, { 4, 6, 1 } };
			case VirtualTerminalObjectType::LineAttributes:
			case VirtualTerminalObjectType::FillAttributes:
				return { { 1, 3, 1 }, { 2, 4, 1 }, { 3, 5, 2 } };
			case VirtualTerminalObjectType::InputAttributes:
			case VirtualTerminalObjectType::ExtendedInputAttributes:
				return { { 1, 3, 1 } };
			case VirtualTerminalObjectType::ObjectPointer:
				return { { 1, 3, 2 } };
			case VirtualTerminalObjectType::ExternalObjectDefinition:
			case VirtualTerminalObjectType::ExternalReferenceNAME:
				return { { 1, 3, 1 }, { 2, 4, 4 }, { 3, 8, 4 } };
			case VirtualTerminalObjectType::ExternalObjectPointer:
				return { { 1, 3, 2 }, { 2, 5, 2 }, { 3, 7, 2 } };
			case VirtualTerminalObjectType::WorkingSetSpecialControls:
				return { { 2, 5, 2 }, { 3, 7, 2 } };
			case VirtualTerminalObjectType::AuxiliaryFunctionType2:
			case VirtualTerminalObjectType::AuxiliaryInputType2:
				return { { 1, 3, 1 } };
			case VirtualTerminalObjectType::AuxiliaryControlDesignatorType2:
				return { { 2, 4, 2 } };
			default:
				return {};
		}
	}

	/// @brief Where the list of child objects starts in a record, and the length of each entry: 6 with its position, 2 without it
	/// @param[in] type The type of the object
	/// @returns The offset of the list and the length of each entry, which is 0 if the list cannot change
	static std::pair<std::size_t, std::size_t> get_children_location(VirtualTerminalObjectType type)
	{
		switch (type)
		{
			case VirtualTerminalObjectType::DataMask:
				return { 8, 6 };
			case VirtualTerminalObjectType::WorkingSet:
			case VirtualTerminalObjectType::AlarmMask:
			case VirtualTerminalObjectType::Container:
				return { 10, 6 };
			case VirtualTerminalObjectType::Key:
				return { 7, 6 };
			case VirtualTerminalObjectType::Button:
				return { 13, 6 };
			case VirtualTerminalObjectType::Animation:
				return { 17, 6 };
			case VirtualTerminalObjectType::AuxiliaryFunctionType2:
			case VirtualTerminalObjectType::AuxiliaryInputType2:
				return { 6, 6 };
			case VirtualTerminalObjectType::InputList:
				return { 13, 2 };
			case VirtualTerminalObjectType::OutputList:
				return { 12, 2 };
			default:
				return { 0, 0 };
		}
	}

	/// @brief Writes a little endian value in a record
	/// @param[in,out] record The record to change
	/// @param[in] offset First byte to write
	/// @param[in] value The value
	/// @param[in] length How many bytes of the value to write
	static void write_value(std::vector<std::uint8_t> &record, std::size_t offset, std::uint32_t value, std::size_t length)
	{
		for (std::size_t i = 0; (i < length) && (offset + i < record.size()); i++)
		{
			record[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
		}
	}

	/// @brief Writes a string in a record, with the length that it has there
	/// @param[in,out] record The record to change
	/// @param[in] offset First byte of the string
	/// @param[in] value The string. If it is shorter it is padded with spaces
	/// @param[in] length The length of the string in the record
	static void write_string(std::vector<std::uint8_t> &record, std::size_t offset, const std::string &value, std::size_t length)
	{
		for (std::size_t i = 0; (i < length) && (offset + i < record.size()); i++)
		{
			record[offset + i] = (i < value.size()) ? static_cast<std::uint8_t>(value[i]) : 0x20;
		}
	}

	/// @brief Writes the attributes of a Graphics Context, which the Graphics Context command changes and which have no AID
	/// @param[in,out] record The record to change
	/// @param[in] context The object
	static void write_graphics_context(std::vector<std::uint8_t> &record, const GraphicsContext &context)
	{
		std::uint32_t zoom = 0;
		std::memcpy(&zoom, &context.viewportZoom, sizeof(zoom));
		write_value(record, 3, context.viewportWidth, 2);
		write_value(record, 5, context.viewportHeight, 2);
		write_value(record, 7, static_cast<std::uint16_t>(context.viewportX), 2);
		write_value(record, 9, static_cast<std::uint16_t>(context.viewportY), 2);
		write_value(record, 15, zoom, 4);
		write_value(record, 19, static_cast<std::uint16_t>(context.cursorX), 2);
		write_value(record, 21, static_cast<std::uint16_t>(context.cursorY), 2);
		write_value(record, 23, context.foregroundColour, 1);
		write_value(record, 24, context.backgroundColour, 1);
		write_value(record, 25, context.fontAttributes, 2);
		write_value(record, 27, context.lineAttributes, 2);
		write_value(record, 29, context.fillAttributes, 2);
		write_value(record, 31, context.format, 1);
		write_value(record, 32, context.options, 1);
		write_value(record, 33, context.transparencyColour, 1);
	}

	/// @brief Writes the pixels of a picture that a Graphics Context changed, without run length encoding
	/// @param[in,out] record The record to change, whose size may change
	/// @param[in] picture The picture
	static void write_pixels(std::vector<std::uint8_t> &record, PictureGraphic &picture)
	{
		constexpr std::size_t HEADER_LENGTH = 17;
		const std::size_t received = record[12] | (record[13] << 8) | (record[14] << 16) | (static_cast<std::size_t>(record[15]) << 24);
		const std::size_t width = picture.get_actual_width();
		const auto &pixels = picture.get_raw_data();
		const std::size_t bits = (PictureGraphic::Format::Monochrome == picture.get_format()) ? 1 : ((PictureGraphic::Format::FourBitColour == picture.get_format()) ? 4 : 8);
		const std::size_t lineLength = (width * bits + 7) / 8;
		std::vector<std::uint8_t> data(lineLength * ((0 == width) ? 0 : (pixels.size() / width)), 0);

		for (std::size_t i = 0; i < data.size() / std::max<std::size_t>(lineLength, 1) * width; i++)
		{
			const std::size_t column = (i % width) * bits;
			data[(i / width) * lineLength + column / 8] |= static_cast<std::uint8_t>(pixels[i] << (8 - bits - (column % 8)));
		}
		const auto begin = record.begin() + HEADER_LENGTH;
		record.insert(record.erase(begin, begin + static_cast<std::ptrdiff_t>(received)), data.begin(), data.end());
		record[10] &= static_cast<std::uint8_t>(~(1U << static_cast<std::uint8_t>(PictureGraphic::Options::RunLengthEncoded)));
		write_value(record, 12, static_cast<std::uint32_t>(data.size()), 4);
	}

	/// @brief Writes what has neither an AID nor a fixed position: strings, points, labels and lists
	/// @param[in,out] record The record to change
	/// @param[in] object The object
	static void write_variable_part(std::vector<std::uint8_t> &record, const std::shared_ptr<VTObject> &object)
	{
		switch (object->get_object_type())
		{
			case VirtualTerminalObjectType::InputString:
			{
				const auto string = std::static_pointer_cast<InputString>(object);
				const std::size_t length = record[16];
				write_string(record, 17, string->get_value(), length);
				write_value(record, 17 + length, string->get_enabled() ? 1 : 0, 1);
			}
			break;

			case VirtualTerminalObjectType::OutputString:
			{
				write_string(record, 16, std::static_pointer_cast<OutputString>(object)->get_value(), record[14] | (record[15] << 8));
			}
			break;

			case VirtualTerminalObjectType::StringVariable:
			{
				write_string(record, 5, std::static_pointer_cast<StringVariable>(object)->get_value(), record[3] | (record[4] << 8));
			}
			break;

			case VirtualTerminalObjectType::InputAttributes:
			{
				write_string(record, 5, std::static_pointer_cast<InputAttributes>(object)->get_validation_string(), record[4]);
			}
			break;

			case VirtualTerminalObjectType::OutputPolygon:
			{
				const auto polygon = std::static_pointer_cast<OutputPolygon>(object);
				for (std::uint8_t i = 0; i < std::min(polygon->get_number_of_points(), record[12]); i++)
				{
					const auto point = polygon->get_point(i);
					write_value(record, 14 + i * 4U, point.xValue, 2);
					write_value(record, 16 + i * 4U, point.yValue, 2);
				}
			}
			break;

			case VirtualTerminalObjectType::WindowMask:
			{
				// First the references to the objects of the window, which have no position.
				const std::uint16_t references = record[14];
				for (std::uint16_t i = references; i < object->get_number_children(); i++)
				{
					const std::size_t offset = 17U + references * 2U + (i - references) * 6U;
					write_value(record, offset + 2, static_cast<std::uint16_t>(object->get_child_x(i)), 2);
					write_value(record, offset + 4, static_cast<std::uint16_t>(object->get_child_y(i)), 2);
				}
			}
			break;

			case VirtualTerminalObjectType::ExternalObjectDefinition:
			{
				const auto &objects = std::static_pointer_cast<ExternalObjectDefinition>(object)->get_objects();
				for (std::size_t i = 0; i < objects.size(); i++)
				{
					write_value(record, 13 + i * 2, objects[i], 2);
				}
			}
			break;

			case VirtualTerminalObjectType::ObjectLabelRefrenceList:
			{
				const auto &labels = std::static_pointer_cast<ObjectLabelReferenceList>(object)->get_labels();
				for (std::size_t i = 0; i < labels.size(); i++)
				{
					write_value(record, 5 + i * 7, labels[i].objectID, 2);
					write_value(record, 7 + i * 7, labels[i].stringVariableID, 2);
					write_value(record, 9 + i * 7, labels[i].fontType, 1);
					write_value(record, 10 + i * 7, labels[i].graphicID, 2);
				}
			}
			break;

			case VirtualTerminalObjectType::PictureGraphic:
			{
				const auto picture = std::static_pointer_cast<PictureGraphic>(object);
				if (0 != picture->get_pixel_revision())
				{
					write_pixels(record, *picture);
				}
			}
			break;

			case VirtualTerminalObjectType::GraphicsContext:
			{
				write_graphics_context(record, *std::static_pointer_cast<GraphicsContext>(object));
			}
			break;

			default:
				break;
		}
	}

	std::vector<std::uint8_t> VirtualTerminalServerManagedWorkingSet::get_current_object_pool() const
	{
		std::vector<std::uint8_t> pool;
		if (!objectPoolInUse)
		{
			return pool;
		}

		// In the order in which they were received
		std::vector<std::pair<std::uint16_t, ObjectRecord>> records(objectRecords.begin(), objectRecords.end());
		std::sort(records.begin(), records.end(), [](const std::pair<std::uint16_t, ObjectRecord> &left, const std::pair<std::uint16_t, ObjectRecord> &right) {
			return std::tie(left.second.file, left.second.offset) < std::tie(right.second.file, right.second.offset);
		});

		for (const auto &entry : records)
		{
			const auto begin = iopFilesRawData[entry.second.file].begin() + static_cast<std::ptrdiff_t>(entry.second.offset);
			std::vector<std::uint8_t> record(begin, begin + static_cast<std::ptrdiff_t>(entry.second.length));
			const auto object = vtObjectTree.find(entry.first);

			if ((vtObjectTree.end() != object) && (nullptr != object->second))
			{
				const auto type = object->second->get_object_type();
				// A picture is not parsed again: decoding its pixels takes long, and nothing in these attributes is corrected.
				const auto received = (VirtualTerminalObjectType::PictureGraphic == type) ? nullptr : parse_record(record);
				const auto children = get_children_location(type);

				for (const auto &location : get_attribute_locations(type))
				{
					std::uint32_t value = 0;
					std::uint32_t receivedValue = 0;
					if (!object->second->get_attribute(location.attributeID, value))
					{
						continue;
					}
					if ((VirtualTerminalObjectType::PictureGraphic == type) && (10 == location.offset))
					{
						// The run length bit belongs to the data, no command changes it.
						constexpr std::uint8_t RUN_LENGTH_ENCODED = 1U << static_cast<std::uint8_t>(PictureGraphic::Options::RunLengthEncoded);
						value = (value & ~static_cast<std::uint32_t>(RUN_LENGTH_ENCODED)) | (record[10] & RUN_LENGTH_ENCODED);
					}
					// What the client sent stays as it was: the tolerant parser may have understood another value.
					if ((nullptr == received) || (!received->get_attribute(location.attributeID, receivedValue)) || (receivedValue != value))
					{
						write_value(record, location.offset, value, location.length);
					}
				}
				for (std::uint16_t i = 0; (0 != children.second) && (i < object->second->get_number_children()); i++)
				{
					const std::size_t offset = children.first + i * children.second;
					write_value(record, offset, object->second->get_child_id(i), 2);
					if (6 == children.second)
					{
						write_value(record, offset + 2, static_cast<std::uint16_t>(object->second->get_child_x(i)), 2);
						write_value(record, offset + 4, static_cast<std::uint16_t>(object->second->get_child_y(i)), 2);
					}
				}
				write_variable_part(record, object->second);
			}
			pool.insert(pool.end(), record.begin(), record.end());
		}
		return pool;
	}

	std::shared_ptr<VTObject> VirtualTerminalServerManagedWorkingSet::parse_record(std::vector<std::uint8_t> record) const
	{
		ReceivedObjects parser;
		std::uint8_t *data = record.data();
		std::uint32_t length = static_cast<std::uint32_t>(record.size());
		parser.set_parse_policy(get_parse_policy());
		if ((!parser.parse_next_object(data, length)) || parser.vtObjectTree.empty())
		{
			return nullptr;
		}
		return parser.vtObjectTree.begin()->second;
	}
} // namespace isobus
