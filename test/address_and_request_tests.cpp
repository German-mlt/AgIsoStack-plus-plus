//================================================================================================
/// @file address_and_request_tests.cpp
///
/// @brief Tests for how an address is claimed and left (ISO 11783-5:2019 4.4.2 and 4.5) and for how
/// requests are answered (ISO 11783-3:2018 5.4.3, 5.4.5 and 5.4.6.1).
/// @copyright 2026 The Open-Agriculture Developers
//================================================================================================
#include <gtest/gtest.h>

#include "isobus/hardware_integration/can_hardware_interface.hpp"
#include "isobus/hardware_integration/virtual_can_plugin.hpp"
#include "isobus/isobus/can_internal_control_function.hpp"
#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/isobus/can_parameter_group_number_request_protocol.hpp"
#include "isobus/isobus/isobus_diagnostic_protocol.hpp"

#include "helpers/test_fixture.hpp"

#include <algorithm>
#include <set>
#include <vector>

using namespace isobus;

class AddressAndRequestTest : public AgIsoStackTestFixture
{
public:
	struct Seen
	{
		std::uint32_t time;
		CANMessageFrame frame;

		std::uint8_t source() const
		{
			return static_cast<std::uint8_t>(frame.identifier);
		}
		std::uint32_t pgn() const
		{
			const std::uint32_t value = (frame.identifier >> 8) & 0x3FFFF;
			return ((value & 0xFF00) < 0xF000) ? (value & 0x3FF00) : value;
		}
		std::uint8_t destination() const
		{
			return static_cast<std::uint8_t>(frame.identifier >> 8);
		}
	};

	VirtualCANPlugin bus;
	std::vector<Seen> seen;
	std::vector<std::shared_ptr<InternalControlFunction>> functions;

	void SetUp() override
	{
		AgIsoStackTestFixture::SetUp();
		bus.open();
		CANHardwareInterface::set_number_of_can_channels(1);
		CANHardwareInterface::assign_can_channel_frame_handler(0, std::make_shared<VirtualCANPlugin>());
		CANHardwareInterface::start(false);
		time_source.update_for_ms(10);
		bus.clear_queue();
	}

	void TearDown() override
	{
		CANHardwareInterface::stop();
		for (auto &function : functions)
		{
			CANNetworkManager::CANNetwork.deactivate_control_function(function);
		}
		AgIsoStackTestFixture::TearDown();
	}

	static NAME name(std::uint32_t identity, bool selfConfigurable = true, std::uint16_t manufacturer = 1264)
	{
		NAME result(0);
		result.set_arbitrary_address_capable(selfConfigurable);
		result.set_industry_group(2);
		result.set_device_class(0);
		result.set_function_code(static_cast<std::uint8_t>(NAME::Function::TaskController));
		result.set_identity_number(identity);
		result.set_manufacturer_code(manufacturer);
		return result;
	}

	std::shared_ptr<InternalControlFunction> create(NAME desired, std::uint8_t address)
	{
		functions.push_back(CANNetworkManager::CANNetwork.create_internal_control_function(desired, 0, address));
		return functions.back();
	}

	void run(std::uint32_t milliseconds, const std::function<void()> &eachMs = nullptr)
	{
		for (std::uint32_t i = 0; i < milliseconds; i++)
		{
			time_source.update_for_ms(1);
			if (eachMs)
			{
				eachMs();
			}
			CANMessageFrame frame;
			while ((!bus.get_queue_empty()) && bus.read_frame(frame))
			{
				seen.push_back({ SystemTiming::get_timestamp_ms(), frame });
			}
		}
	}

	std::vector<Seen> take(std::uint32_t pgn)
	{
		std::vector<Seen> result;
		std::copy_if(seen.begin(), seen.end(), std::back_inserter(result), [pgn](const Seen &item) { return item.pgn() == pgn; });
		seen.clear();
		return result;
	}

	static void receive(std::uint32_t identifier, std::initializer_list<std::uint8_t> data)
	{
		CANMessageFrame frame = {};
		frame.channel = 0;
		frame.identifier = identifier;
		frame.isExtendedFrame = true;
		frame.dataLength = static_cast<std::uint8_t>(data.size());
		std::copy(data.begin(), data.end(), frame.data);
		CANNetworkManager::CANNetwork.process_receive_can_message_frame(frame);
	}

	static void claim(std::uint8_t address, NAME claimed)
	{
		const std::uint64_t value = claimed.get_full_name();
		const auto byte = [value](int i) { return static_cast<std::uint8_t>(value >> (8 * i)); };
		receive(0x18EEFF00 | address, { byte(0), byte(1), byte(2), byte(3), byte(4), byte(5), byte(6), byte(7) });
	}

	static void request(std::uint32_t pgn, std::uint8_t source, std::uint8_t destination)
	{
		receive(0x18EA0000 | (static_cast<std::uint32_t>(destination) << 8) | source,
		        { static_cast<std::uint8_t>(pgn), static_cast<std::uint8_t>(pgn >> 8), static_cast<std::uint8_t>(pgn >> 16) });
	}

	static bool send(const std::shared_ptr<InternalControlFunction> &function)
	{
		const std::array<std::uint8_t, 8> data{ 1, 2, 3, 4, 5, 6, 7, 8 };
		return CANNetworkManager::CANNetwork.send_can_message(0xFE49, data.data(), 8, function);
	}

	static void command(NAME commanded, std::uint8_t address, std::uint8_t source)
	{
		const std::uint64_t value = commanded.get_full_name();
		const auto byte = [value](int i) { return static_cast<std::uint8_t>(value >> (8 * i)); };
		receive(0x1CECFF00 | source, { 0x20, 9, 0, 2, 0xFF, 0xD8, 0xFE, 0x00 });
		receive(0x1CEBFF00 | source, { 1, byte(0), byte(1), byte(2), byte(3), byte(4), byte(5), byte(6) });
		receive(0x1CEBFF00 | source, { 2, byte(7), address, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF });
	}
};

// Request, 250 ms + RTxD, claim, 250 ms, and only then anything else. A request for the claim is answered meanwhile.
TEST_F(AddressAndRequestTest, SilentUntilTheClaimIsConfirmed)
{
	const auto function = create(name(1), 0x90);
	run(900, [&] { send(function); });
	const auto all = seen;
	const auto first = [&](std::uint32_t pgn) {
		return std::find_if(all.begin(), all.end(), [pgn](const Seen &item) { return item.pgn() == pgn; })->time;
	};
	ASSERT_EQ(take(0xFE49).empty(), false);
	EXPECT_EQ(all.front().pgn(), 0xEA00U);
	EXPECT_EQ(all.front().source(), 0xFE);
	EXPECT_GE(first(0xEE00) - first(0xEA00), 250U);
	EXPECT_LE(first(0xEE00) - first(0xEA00), 250U + 153U + 3U);
	EXPECT_GE(first(0xFE49) - first(0xEE00), 249U); // Read 1 ms apart
	EXPECT_LE(first(0xFE49) - first(0xEE00), 253U);

	const auto second = create(name(2), 0x91);
	while (!second->get_address_valid())
	{
		run(1);
	}
	seen.clear();
	request(0xEE00, 0x33, 0xFF);
	run(5);
	const auto answers = take(0xEE00);
	EXPECT_EQ(answers.size(), 2U);
	EXPECT_TRUE(std::any_of(answers.begin(), answers.end(), [](const Seen &item) { return 0x91 == item.source(); }));
	EXPECT_FALSE(second->get_address_claim_confirmed());
	EXPECT_FALSE(send(second));
	// The answer does not start the time again
	run(250);
	EXPECT_TRUE(second->get_address_claim_confirmed());
	EXPECT_TRUE(send(second));
}

// Devices that are switched on together do not claim at the same time
TEST_F(AddressAndRequestTest, RandomDelayDiffers)
{
	for (std::uint8_t i = 0; i < 8; i++)
	{
		create(name(1000 + i), 0x90 + i);
	}
	run(500);
	std::set<std::uint32_t> times;
	for (const auto &item : take(0xEE00))
	{
		times.insert(item.time);
	}
	EXPECT_GE(times.size(), 4U);
}

// An address in use is not taken from its owner by one that can use another, whatever the NAMEs
TEST_F(AddressAndRequestTest, AddressInUse)
{
	claim(0x90, name(5000, true, 2000));
	claim(0x80, name(5001, true, 2000));
	const auto function = create(name(1), 0x90);
	run(700);
	EXPECT_EQ(function->get_address(), 0x81);
	EXPECT_TRUE(function->get_address_claim_confirmed());
	for (const auto &item : take(0xEE00))
	{
		EXPECT_EQ(item.source(), 0x81);
	}

	// It can only use its own address: here the NAME decides
	claim(0x92, name(5002, true, 2000));
	const auto fixed = create(name(3, false), 0x92);
	run(700);
	EXPECT_EQ(fixed->get_address(), 0x92);
}

// Another claim for our address before ours is confirmed, or while we answer a request
TEST_F(AddressAndRequestTest, LosesTheAddress)
{
	const auto function = create(name(1000), 0x90);
	while (!function->get_address_valid())
	{
		run(1);
	}
	run(100);
	claim(0x90, name(1));
	seen.clear();
	run(1000, [&] { send(function); });
	EXPECT_EQ(function->get_address(), 0x80);
	std::uint32_t claimed = 0;
	for (const auto &item : seen)
	{
		EXPECT_EQ(item.source(), 0x80);
		if ((0xEE00 == item.pgn()) && (0 == claimed))
		{
			claimed = item.time;
		}
		if (0xFE49 == item.pgn())
		{
			ASSERT_NE(claimed, 0U);
			ASSERT_GE(item.time - claimed, 249U);
		}
	}

	// The answer to a request is pending when a stronger claim comes
	const auto requested = [&] {
		const std::uint8_t data[3] = { 0x00, 0xEE, 0x00 };
		function->process_rx_message_for_address_claiming(CANMessage(CANMessage::Type::Receive, CANIdentifier(0x18EAFF33), data, 3, nullptr, nullptr, 0));
	};
	requested();
	claim(0x80, name(2));
	run(1000);
	EXPECT_EQ(function->get_address(), 0x81);
	// And a weaker one: we keep it and say so
	seen.clear();
	requested();
	claim(0x81, name(5000, true, 2000));
	run(50);
	EXPECT_EQ(function->get_address(), 0x81);
	EXPECT_FALSE(take(0xEE00).empty());
}

// Without a free address, every request is answered with "cannot claim" and nothing else is sent
TEST_F(AddressAndRequestTest, CannotClaimIsRepeatedOnRequest)
{
	for (std::uint32_t address = 128; address <= 247; address++)
	{
		claim(static_cast<std::uint8_t>(address), name(address, true, 3));
	}
	const auto function = create(name(9999, true, 2000), 0x90);
	run(700, [&] { send(function); });
	auto answers = take(0xEE00);
	ASSERT_EQ(answers.size(), 1U);
	EXPECT_EQ(answers.front().source(), 0xFE);
	EXPECT_FALSE(function->get_address_valid());
	for (int i = 0; i < 3; i++)
	{
		request(0xEE00, 0x85, 0xFF);
		run(170, [&] { send(function); });
		EXPECT_TRUE(std::all_of(seen.begin(), seen.end(), [](const Seen &item) { return 0xEE00 == item.pgn(); }));
		answers = take(0xEE00);
		ASSERT_EQ(answers.size(), 1U);
		EXPECT_EQ(answers.front().source(), 0xFE);
	}
}

// Up to 247 are used when the lower ones are taken
TEST_F(AddressAndRequestTest, WholeRange)
{
	for (std::uint32_t address = 128; address <= 240; address++)
	{
		claim(static_cast<std::uint8_t>(address), name(address, true, 3));
	}
	const auto function = create(name(9999, true, 2000), 0x90);
	run(700);
	EXPECT_EQ(function->get_address(), 241);
}

// A commanded address is used, or answered with the one we keep
TEST_F(AddressAndRequestTest, CommandedAddress)
{
	const auto function = create(name(1000), 0xF7);
	run(1000); // Those that do not answer our request for claims are forgotten: the others come later
	claim(0x33, name(1, true, 3));
	const auto commandTo = [&](std::uint8_t address) {
		seen.clear();
		command(name(1000), address, 0x33);
		run(5);
		const auto answers = take(0xEE00);
		EXPECT_EQ(answers.size(), 1U) << static_cast<int>(address);
		run(300);
		return answers.empty() ? 0 : answers.front().source();
	};
	EXPECT_EQ(commandTo(0x95), 0x95);
	EXPECT_EQ(commandTo(0x04), 0x95); // Belongs to another function
	EXPECT_EQ(commandTo(0xFE), 0x95);
	claim(0xA0, name(1, true, 5)); // Wins
	EXPECT_EQ(commandTo(0xA0), 0x95);
	claim(0xA1, name(1, true, 2000)); // Loses
	EXPECT_EQ(commandTo(0xA1), 0xA1);
	EXPECT_EQ(commandTo(0xF7), 0xF7); // The one assigned to its function
	EXPECT_EQ(function->get_address(), 0xF7);
}

// The answer goes to the one that asked, with priority 6
TEST_F(AddressAndRequestTest, Acknowledgements)
{
	const auto function = create(name(1000), 0x90);
	run(1000);
	claim(0x33, name(1, true, 3));
	seen.clear();
	const auto ask = [&](std::uint32_t pgn, std::uint8_t destination) {
		request(pgn, 0x33, destination);
		run(5);
		const auto answers = seen;
		seen.clear();
		return answers;
	};
	const auto check = [&](std::uint32_t pgn, std::uint8_t control) {
		const auto answers = ask(pgn, 0x90);
		ASSERT_EQ(answers.size(), 1U);
		EXPECT_EQ(answers.front().frame.identifier, 0x18E83390U);
		const std::vector<std::uint8_t> expected{ control, 0xFF, 0xFF, 0xFF, 0x33, static_cast<std::uint8_t>(pgn), static_cast<std::uint8_t>(pgn >> 8), static_cast<std::uint8_t>(pgn >> 16) };
		EXPECT_TRUE(std::equal(expected.begin(), expected.end(), answers.front().frame.data));
	};
	check(0xFEF1, 1); // Not supported
	EXPECT_TRUE(ask(0xFEF1, 0xFF).empty());
	check(0xEC00, 0); // Groups of functions in use
	check(0xC700, 0);
	EXPECT_TRUE(ask(0xEC00, 0xFF).empty());
	check(0xCB00, 1);
	const auto protocol = function->get_pgn_request_protocol().lock();
	ASSERT_NE(protocol, nullptr);
	protocol->add_group_function(0xCB00);
	check(0xCB00, 0);
	protocol->add_group_function(0xCB00); // A second user
	protocol->remove_group_function(0xCB00);
	check(0xCB00, 0);
	protocol->remove_group_function(0xCB00);
	check(0xCB00, 1);

	// The claim is its own answer, to everyone
	const auto answers = ask(0xEE00, 0x90);
	ASSERT_EQ(answers.size(), 1U);
	EXPECT_EQ(answers.front().frame.identifier, 0x18EEFF90U);
}

// A long answer to a global request goes by BAM; to a specific one, by RTS to that control function
TEST_F(AddressAndRequestTest, LongAnswers)
{
	const auto function = create(name(1000), 0x90);
	run(1000);
	claim(0x33, name(1, true, 3));
	claim(0x34, name(2, true, 3));
	DiagnosticProtocol diagnostic(function);
	diagnostic.initialize();
	diagnostic.set_software_id_field(0, "Software of more than 8 bytes");
	const auto first = [&]() {
		run(30, [&] { diagnostic.update(); });
		const auto messages = take(0xEC00);
		return messages.empty() ? Seen{ 0, {} } : messages.front();
	};
	request(0xFEDA, 0x33, 0xFF);
	auto answer = first();
	EXPECT_EQ(answer.frame.identifier, 0x1CECFF90U);
	EXPECT_EQ(answer.frame.data[0], 0x20);
	run(1500);
	seen.clear();

	request(0xFEDA, 0x33, 0x90);
	answer = first();
	EXPECT_EQ(answer.frame.identifier, 0x1CEC3390U);
	EXPECT_EQ(answer.frame.data[0], 0x10);
	run(1500);
	seen.clear();

	// Two that ask at once
	request(0xFEDA, 0x33, 0x90);
	request(0xFEDA, 0x34, 0x90);
	answer = first();
	EXPECT_EQ(answer.frame.identifier, 0x1CECFF90U);
	diagnostic.terminate();
}

// Somebody else uses our address: we claim it again, and only the owner reports it (ISO 11783-5:2019 4.4.4.3)
TEST_F(AddressAndRequestTest, AddressViolation)
{
	const auto first = create(name(1000), 0x90);
	const auto second = create(name(1001), 0x91);
	run(1000);
	DiagnosticProtocol firstDiagnostic(first);
	DiagnosticProtocol secondDiagnostic(second);
	firstDiagnostic.initialize();
	secondDiagnostic.initialize();
	seen.clear();
	receive(0x18FE4991, { 1, 2, 3, 4, 5, 6, 7, 8 });
	run(5);
	const auto claims = take(0xEE00);
	ASSERT_EQ(claims.size(), 1U);
	EXPECT_EQ(claims.front().source(), 0x91);
	const DiagnosticProtocol::DiagnosticTroubleCode code(2000 + 0x91, DiagnosticProtocol::FailureModeIdentifier::ConditionExists, DiagnosticProtocol::LampStatus::None);
	EXPECT_TRUE(secondDiagnostic.get_diagnostic_trouble_code_active(code));
	EXPECT_FALSE(firstDiagnostic.get_diagnostic_trouble_code_active(code));
	run(2100, [&] { firstDiagnostic.update(); secondDiagnostic.update(); });
	const auto reports = take(0xFECA);
	EXPECT_GE(reports.size(), 2U);
	EXPECT_TRUE(std::all_of(reports.begin(), reports.end(), [](const Seen &item) { return 0x91 == item.source(); }));
	firstDiagnostic.terminate();
	secondDiagnostic.terminate();
}

// Without functionalities to tell, the request for them is answered as not supported
TEST_F(AddressAndRequestTest, NoFunctionalities)
{
	const auto function = create(name(1000), 0x90);
	run(1000);
	claim(0x33, name(1, true, 3));
	DiagnosticProtocol diagnostic(function);
	diagnostic.initialize();
	for (const bool listed : { true, false })
	{
		seen.clear();
		request(0xFC8E, 0x33, 0x90);
		run(30, [&] { diagnostic.update(); });
		const auto answers = seen;
		ASSERT_EQ(answers.size(), 1U);
		EXPECT_EQ(answers.front().pgn(), listed ? 0xFC8EU : 0xE800U);
		diagnostic.ControlFunctionFunctionalitiesMessageInterface.set_functionality_is_supported(ControlFunctionFunctionalities::Functionalities::MinimumControlFunction, 1, false);
	}
	diagnostic.terminate();
}
