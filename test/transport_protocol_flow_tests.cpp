//================================================================================================
/// @file transport_protocol_flow_tests.cpp
///
/// @brief Tests for the flow control of TP and ETP: hold, repeated packets and refused connections
/// (ISO 11783-3:2018 5.10.3.4.2, 5.10.4.3, 5.10.6.1 and 5.11.5.4).
/// @copyright 2026 The Open-Agriculture Developers
//================================================================================================
#include <gtest/gtest.h>

#include "isobus/isobus/can_extended_transport_protocol.hpp"
#include "isobus/isobus/can_transport_protocol.hpp"
#include "isobus/utility/system_timing.hpp"

#include "helpers/control_function_helpers.hpp"
#include "helpers/messaging_helpers.hpp"
#include "helpers/test_fixture.hpp"

#include <algorithm>
#include <vector>

using namespace isobus;

namespace
{
	constexpr std::uint32_t TEST_PGN = 0xE700;
	constexpr std::uint32_t OTHER_PGN = 0xCB00;

	struct TP
	{
		using Manager = TransportProtocolManager;
		static constexpr std::uint32_t CM = 0xEC00;
		static constexpr std::uint32_t DT = 0xEB00;
		static constexpr std::size_t SIZE = 20 * 7 - 3; // 20 packets, the last one not full
		static constexpr std::uint8_t RTS = 0x10, CTS = 0x11, EOMA = 0x13, BAD_NUMBER = 7;
	};
	struct ETP
	{
		using Manager = ExtendedTransportProtocolManager;
		static constexpr std::uint32_t CM = 0xC800;
		static constexpr std::uint32_t DT = 0xC700;
		static constexpr std::size_t SIZE = 300 * 7 - 3;
		static constexpr std::uint8_t RTS = 0x14, CTS = 0x15, EOMA = 0x17, BAD_NUMBER = 15;
	};

	struct Frame
	{
		std::uint32_t pgn;
		std::array<std::uint8_t, 8> data;
	};
}

template<typename P>
class TransportFlowTest : public AgIsoStackTestFixture
{
public:
	std::shared_ptr<InternalControlFunction> ours = test_helpers::create_mock_internal_control_function(0x01);
	std::shared_ptr<ControlFunction> peer = test_helpers::create_mock_control_function(0x02);
	std::shared_ptr<ControlFunction> peer2 = test_helpers::create_mock_control_function(0x03);
	std::vector<Frame> sent;
	std::vector<std::uint8_t> received;
	std::vector<std::uint8_t> payload;
	int finished = 0;
	bool success = false;
	CANNetworkConfiguration configuration;
	typename P::Manager manager{
		[this](std::uint32_t pgn, CANDataSpan data, std::shared_ptr<InternalControlFunction>, std::shared_ptr<ControlFunction>, CANIdentifier::CANPriority) {
			Frame frame{ pgn, {} };
			std::copy(data.begin(), data.begin() + 8, frame.data.begin());
			sent.push_back(frame);
			return true;
		},
		[this](const CANMessage &message) { received.assign(message.get_data().begin(), message.get_data().end()); },
		&configuration
	};

	TransportFlowTest()
	{
		for (std::size_t i = 0; i < P::SIZE; i++)
		{
			payload.push_back(static_cast<std::uint8_t>(i * 31 + i / 251));
		}
	}

	std::size_t packets() const
	{
		return (P::SIZE + 6) / 7;
	}

	void give(std::uint32_t pgn, const std::array<std::uint8_t, 8> &data, std::shared_ptr<ControlFunction> from)
	{
		manager.process_message(test_helpers::create_message(7, pgn, ours, from, data.data(), 8));
	}

	void run(std::uint32_t milliseconds)
	{
		for (std::uint32_t i = 0; i < milliseconds; i += 5)
		{
			manager.update();
			time_source.simulate_delay_ms(5);
		}
		manager.update();
	}

	void clear_to_send(std::uint8_t count, std::uint32_t next)
	{
		std::array<std::uint8_t, 8> data{ P::CTS, count, static_cast<std::uint8_t>(next), 0xFF, 0xFF, TEST_PGN & 0xFF, (TEST_PGN >> 8) & 0xFF, 0 };
		if (0xC800 == P::CM)
		{
			data[3] = static_cast<std::uint8_t>(next >> 8);
			data[4] = static_cast<std::uint8_t>(next >> 16);
		}
		give(P::CM, data, peer);
	}

	void end_of_message()
	{
		std::array<std::uint8_t, 8> data{ P::EOMA, P::SIZE & 0xFF, (P::SIZE >> 8) & 0xFF, static_cast<std::uint8_t>(packets()), 0xFF, TEST_PGN & 0xFF, (TEST_PGN >> 8) & 0xFF, 0 };
		if (0xC800 == P::CM)
		{
			data[3] = data[4] = 0;
		}
		give(P::CM, data, peer);
	}

	void request_to_send(std::uint32_t pgn, std::shared_ptr<ControlFunction> from)
	{
		std::array<std::uint8_t, 8> data{ P::RTS, P::SIZE & 0xFF, (P::SIZE >> 8) & 0xFF, static_cast<std::uint8_t>(packets()), 16, static_cast<std::uint8_t>(pgn), static_cast<std::uint8_t>(pgn >> 8), 0 };
		if (0xC800 == P::CM)
		{
			data[3] = data[4] = 0;
		}
		give(P::CM, data, from);
	}

	void start()
	{
		std::unique_ptr<CANMessageData> data(new CANMessageDataView(payload.data(), payload.size()));
		ASSERT_TRUE(manager.protocol_transmit_message(
		  TEST_PGN, data, ours, peer, [](std::uint32_t, std::uint32_t, std::shared_ptr<InternalControlFunction>, std::shared_ptr<ControlFunction>, bool successful, void *parent) {
			  static_cast<TransportFlowTest *>(parent)->finished++;
			  static_cast<TransportFlowTest *>(parent)->success = successful;
		  },
		  this));
		ASSERT_EQ(sent.size(), 1U);
		ASSERT_EQ(sent.front().data[0], P::RTS);
		sent.clear();
	}

	/// @brief The packets sent since the last call, by their number in the message. Checks their content.
	std::vector<std::size_t> take_packets()
	{
		std::vector<std::size_t> numbers;
		std::size_t offset = 0;
		for (const auto &frame : sent)
		{
			if ((P::CM == frame.pgn) && (0x16 == frame.data[0])) // DPO
			{
				offset = frame.data[2] | (frame.data[3] << 8) | (frame.data[4] << 16);
			}
			if (P::DT == frame.pgn)
			{
				const std::size_t number = offset + frame.data[0];
				for (std::size_t i = 0; i < 7; i++)
				{
					const std::size_t index = (number - 1) * 7 + i;
					EXPECT_EQ(frame.data[1 + i], index < payload.size() ? payload[index] : 0xFF);
				}
				numbers.push_back(number);
			}
		}
		sent.clear();
		return numbers;
	}

	/// @brief Gives one packet of the message to the manager
	void data_packet(std::size_t number, std::size_t offset)
	{
		std::array<std::uint8_t, 8> data{ static_cast<std::uint8_t>(number - offset), 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
		for (std::size_t i = 0; i < 7; i++)
		{
			const std::size_t index = (number - 1) * 7 + i;
			if (index < payload.size())
			{
				data[1 + i] = payload[index];
			}
		}
		give(P::DT, data, peer);
	}

	int aborts(std::uint8_t reason, std::uint32_t pgn = TEST_PGN) const
	{
		return static_cast<int>(std::count_if(sent.begin(), sent.end(), [&](const Frame &frame) {
			return (P::CM == frame.pgn) && (0xFF == frame.data[0]) && (reason == frame.data[1]) && (static_cast<std::uint8_t>(pgn >> 8) == frame.data[6]);
		}));
	}

	static std::vector<std::size_t> range(std::size_t first, std::size_t last)
	{
		std::vector<std::size_t> numbers;
		for (; first <= last; first++)
		{
			numbers.push_back(first);
		}
		return numbers;
	}

	/// @brief The last CTS that was sent: the number of packets and the first of them
	std::pair<std::size_t, std::size_t> take_clear_to_send()
	{
		std::pair<std::size_t, std::size_t> result{ 0, 0 };
		for (const auto &frame : sent)
		{
			if ((P::CM == frame.pgn) && (P::CTS == frame.data[0]))
			{
				result = { frame.data[1], frame.data[2] | ((0xC800 == P::CM) ? ((frame.data[3] << 8) | (frame.data[4] << 16)) : 0) };
			}
		}
		sent.clear();
		return result;
	}

	void offset(std::uint8_t count, std::size_t value)
	{
		if (0xC800 == P::CM)
		{
			give(P::CM, { 0x16, count, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), 0, TEST_PGN & 0xFF, (TEST_PGN >> 8) & 0xFF, 0 }, peer);
		}
	}
};

using Protocols = ::testing::Types<TP, ETP>;
TYPED_TEST_SUITE(TransportFlowTest, Protocols);

// A CTS for 0 packets holds the connection, at the beginning, half way and after the last packet
TYPED_TEST(TransportFlowTest, SenderWaitsWhileOnHold)
{
	this->start();
	for (int i = 0; i < 4; i++)
	{
		this->clear_to_send(0, 0xFFFFFF);
		this->run(500);
	}
	EXPECT_TRUE(this->sent.empty());
	ASSERT_TRUE(this->manager.has_session(this->ours, this->peer));

	this->clear_to_send(16, 1);
	this->run(50);
	EXPECT_EQ(this->take_packets(), this->range(1, 16));
	for (int i = 0; i < 4; i++)
	{
		this->clear_to_send(0, 0xFFFFFF);
		this->run(500);
	}
	EXPECT_TRUE(this->sent.empty());

	for (std::size_t next = 17; next <= this->packets(); next += 16)
	{
		this->clear_to_send(16, static_cast<std::uint32_t>(next));
		this->run(50);
		// No packet beyond the end of the message
		EXPECT_EQ(this->take_packets(), this->range(next, std::min(next + 15, this->packets())));
	}
	for (int i = 0; i < 4; i++)
	{
		this->clear_to_send(0, 0xFFFFFF);
		this->run(500);
	}
	EXPECT_TRUE(this->sent.empty());
	ASSERT_EQ(this->finished, 0);
	this->end_of_message();
	EXPECT_EQ(this->finished, 1);
	EXPECT_TRUE(this->success);
	EXPECT_TRUE(this->sent.empty());
}

// After a hold the next CTS has to come in T4 = 1050 ms, and the connection is closed with an abort
TYPED_TEST(TransportFlowTest, HoldTimeout)
{
	this->start();
	this->clear_to_send(0, 0xFFFFFF);
	this->run(1040);
	EXPECT_TRUE(this->sent.empty());
	ASSERT_TRUE(this->manager.has_session(this->ours, this->peer));
	this->run(30);
	EXPECT_EQ(this->aborts(3), 1);
	EXPECT_EQ(this->finished, 1);
	EXPECT_FALSE(this->success);
}

// An RTS that nobody answers opens no connection, so there is none to abort
TYPED_TEST(TransportFlowTest, NoAbortWithoutAnswer)
{
	this->start();
	this->run(1240);
	ASSERT_TRUE(this->manager.has_session(this->ours, this->peer));
	this->run(30);
	EXPECT_TRUE(this->sent.empty());
	EXPECT_EQ(this->finished, 1);
}

// The receiver lost a packet: the data goes on from that one, also when it was one of the last
TYPED_TEST(TransportFlowTest, SenderRepeatsPackets)
{
	this->start();
	this->clear_to_send(16, 1);
	this->run(50);
	EXPECT_EQ(this->take_packets(), this->range(1, 16));
	this->clear_to_send(16, 5);
	this->run(50);
	EXPECT_EQ(this->take_packets(), this->range(5, 20));

	std::size_t next = 21;
	for (; next <= this->packets(); next += 16)
	{
		this->clear_to_send(16, static_cast<std::uint32_t>(next));
		this->run(50);
		this->take_packets();
	}
	const std::size_t last = this->packets();
	this->clear_to_send(1, static_cast<std::uint32_t>(last - 2));
	this->run(50);
	EXPECT_EQ(this->take_packets(), this->range(last - 2, last - 2));
	this->clear_to_send(16, static_cast<std::uint32_t>(last - 1));
	this->run(50);
	EXPECT_EQ(this->take_packets(), this->range(last - 1, last));
	this->end_of_message();
	EXPECT_EQ(this->finished, 1);
	EXPECT_TRUE(this->success);
}

// The same packet is not sent again for ever
TYPED_TEST(TransportFlowTest, SenderLimitsRepetitions)
{
	this->start();
	this->clear_to_send(8, 1);
	this->run(50);
	for (int i = 0; i < 2; i++)
	{
		this->clear_to_send(8, 3);
		this->run(50);
		EXPECT_EQ(this->aborts(5), 0);
	}
	this->clear_to_send(8, 3);
	EXPECT_EQ(this->aborts(5), 1);
	EXPECT_EQ(this->finished, 1);
	EXPECT_FALSE(this->success);
}

// A CTS cannot skip packets, nor start at packet 0
TYPED_TEST(TransportFlowTest, SenderRefusesWrongNumbers)
{
	for (std::uint32_t wrong : { 0U, 10U, static_cast<std::uint32_t>(this->packets() + 1) })
	{
		this->start();
		this->clear_to_send(8, 1);
		this->run(50);
		this->clear_to_send(8, wrong);
		EXPECT_EQ(this->aborts(TypeParam::BAD_NUMBER), 1) << wrong;
		this->sent.clear();
	}
}

// Packets that were lost on their way to us are asked for again once the last one of the CTS arrives
TYPED_TEST(TransportFlowTest, ReceiverAsksAgain)
{
	this->request_to_send(TEST_PGN, this->peer);
	std::size_t lost = 7;
	std::size_t tries = 0;
	auto cts = this->take_clear_to_send();
	ASSERT_EQ(cts.second, 1U);
	ASSERT_GT(cts.first, 8U);
	while (this->received.empty() && (++tries < 100))
	{
		const std::size_t last = cts.second + cts.first - 1;
		this->offset(static_cast<std::uint8_t>(cts.first), cts.second - 1);
		for (std::size_t number = cts.second; number <= last; number++)
		{
			if ((number == lost) || ((number == lost + 1) && (lost != 0)))
			{
				continue; // Two in a row, only the first time
			}
			ASSERT_TRUE((number == last) || this->sent.empty());
			this->data_packet(number, (0xC800 == TypeParam::CM) ? cts.second - 1 : 0);
		}
		EXPECT_EQ(this->aborts(3) + this->aborts(5) + this->aborts(7), 0);
		if (!this->received.empty())
		{
			break;
		}
		const auto next = this->take_clear_to_send();
		ASSERT_EQ(next.second, (0 != lost) ? lost : last + 1);
		lost = 0;
		cts = next;
	}
	EXPECT_EQ(this->received, this->payload);
	ASSERT_FALSE(this->sent.empty());
	EXPECT_EQ(this->sent.back().data[0], TypeParam::EOMA);
}

TYPED_TEST(TransportFlowTest, ReceiverLimitsRepetitions)
{
	this->request_to_send(TEST_PGN, this->peer);
	for (int i = 0; i < 3; i++)
	{
		const auto cts = this->take_clear_to_send();
		ASSERT_EQ(cts.second, (0 == i) ? 1U : 3U);
		const std::size_t base = (0xC800 == TypeParam::CM) ? cts.second - 1 : 0;
		this->offset(static_cast<std::uint8_t>(cts.first), cts.second - 1);
		for (std::size_t number = cts.second; number < cts.second + cts.first; number++)
		{
			if (3 != number)
			{
				this->data_packet(number, base);
			}
		}
	}
	EXPECT_EQ(this->aborts(5), 1);
	EXPECT_FALSE(this->manager.has_session(this->peer, this->ours));
}

// With a connection open, one for another PGN is refused and the open one goes on
TYPED_TEST(TransportFlowTest, ReceiverKeepsTheOpenConnection)
{
	this->request_to_send(TEST_PGN, this->peer);
	const auto cts = this->take_clear_to_send();
	this->offset(static_cast<std::uint8_t>(cts.first), 0);
	this->data_packet(1, 0);
	this->request_to_send(OTHER_PGN, this->peer);
	EXPECT_EQ(this->aborts(1, OTHER_PGN), 1);
	EXPECT_EQ(this->sent.size(), 1U);
	this->sent.clear();
	for (std::size_t number = 2; number <= cts.first; number++)
	{
		this->data_packet(number, 0);
	}
	EXPECT_EQ(this->take_clear_to_send().second, cts.first + 1);
}

// The same RTS again gets its place back also when all the places are in use
TYPED_TEST(TransportFlowTest, RepeatedRequestWithAllPlacesInUse)
{
	this->configuration.set_max_number_transport_protocol_sessions(2);
	this->request_to_send(TEST_PGN, this->peer);
	this->request_to_send(TEST_PGN, this->peer2);
	this->sent.clear();
	this->request_to_send(TEST_PGN, this->peer);
	EXPECT_EQ(this->aborts(1), 0);
	EXPECT_EQ(this->take_clear_to_send().second, 1U);
}

// A CTS that cannot be sent at once is sent later
TEST(TransportFlowRetryTest, ReceiverRepeatsAFailedClearToSend)
{
	auto ours = test_helpers::create_mock_internal_control_function(0x01);
	auto peer = test_helpers::create_mock_control_function(0x02);
	bool working = true;
	int clearToSend = 0;
	CANNetworkConfiguration configuration;
	TransportProtocolManager manager([&](std::uint32_t, CANDataSpan data, std::shared_ptr<InternalControlFunction>, std::shared_ptr<ControlFunction>, CANIdentifier::CANPriority) {
		clearToSend += working && (0x11 == data[0]);
		return working;
	},
	                                 nullptr,
	                                 &configuration);
	manager.process_message(test_helpers::create_message(7, 0xEC00, ours, peer, { 0x10, 14, 0, 2, 1, 0, 0xE7, 0 }));
	ASSERT_EQ(clearToSend, 1);
	working = false;
	manager.process_message(test_helpers::create_message(7, 0xEB00, ours, peer, { 1, 1, 2, 3, 4, 5, 6, 7 }));
	ASSERT_EQ(clearToSend, 1);
	working = true;
	manager.update();
	EXPECT_EQ(clearToSend, 2);
}
