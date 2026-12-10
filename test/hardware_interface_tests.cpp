#include <gtest/gtest.h>

#include "isobus/hardware_integration/can_hardware_interface.hpp"
#include "isobus/hardware_integration/virtual_can_plugin.hpp"
#include "isobus/utility/system_timing.hpp"
#include "isobus/utility/time_source.hpp"

#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

using namespace isobus;

TEST(HARDWARE_INTERFACE_TESTS, SendMessageToHardware)
{
	auto sender = std::make_shared<VirtualCANPlugin>();
	auto receiver = std::make_shared<VirtualCANPlugin>();
	CANHardwareInterface::set_number_of_can_channels(1);
	CANHardwareInterface::assign_can_channel_frame_handler(0, sender);
	CANHardwareInterface::start();

	CANMessageFrame fakeFrame;
	memset(&fakeFrame, 0, sizeof(CANMessageFrame));
	fakeFrame.identifier = 0x613;
	fakeFrame.isExtendedFrame = false;
	fakeFrame.dataLength = 1;
	fakeFrame.data[0] = 0x01;
	fakeFrame.channel = 0;

	CANMessageFrame receiveFrame;
	memset(&receiveFrame, 0, sizeof(CANMessageFrame));
	auto future = std::async(std::launch::async, [&] { receiver->read_frame(receiveFrame); });

	isobus::send_can_message_frame_to_hardware(fakeFrame);

	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	EXPECT_EQ(fakeFrame.identifier, 0x613);
	EXPECT_EQ(fakeFrame.isExtendedFrame, false);
	EXPECT_EQ(fakeFrame.dataLength, 1);
	EXPECT_EQ(fakeFrame.data[0], 0x01);

	CANHardwareInterface::stop();
}

TEST(HARDWARE_INTERFACE_TESTS, ReceiveMessageFromHardware)
{
	auto device = std::make_shared<VirtualCANPlugin>();
	CANHardwareInterface::set_number_of_can_channels(1);
	CANHardwareInterface::assign_can_channel_frame_handler(0, device);
	CANHardwareInterface::start();

	CANMessageFrame fakeFrame;
	memset(&fakeFrame, 0, sizeof(CANMessageFrame));
	fakeFrame.identifier = 0x613;
	fakeFrame.isExtendedFrame = false;
	fakeFrame.dataLength = 1;
	fakeFrame.data[0] = 0x01;
	fakeFrame.channel = 0;

	int messageCount = 0;
	std::function<void(const CANMessageFrame &)> receivedCallback = [&messageCount](const CANMessageFrame &frame) {
		messageCount += 1;

		EXPECT_EQ(frame.identifier, 0x613);
		EXPECT_EQ(frame.isExtendedFrame, false);
		EXPECT_EQ(frame.dataLength, 1);
		EXPECT_EQ(frame.data[0], 0x01);
	};

	CANHardwareInterface::get_can_frame_received_event_dispatcher().add_listener(receivedCallback);

	device->write_frame_as_if_received(fakeFrame);

	auto future = std::async(std::launch::async, [&messageCount] { while (messageCount == 0 && CANHardwareInterface::is_running()); });
	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	CANHardwareInterface::stop();
}

TEST(HARDWARE_INTERFACE_TESTS, MessageFrameSentEventListener)
{
	auto receiver = std::make_shared<VirtualCANPlugin>();
	auto sender = std::make_shared<VirtualCANPlugin>();
	CANHardwareInterface::set_number_of_can_channels(1);
	CANHardwareInterface::assign_can_channel_frame_handler(0, sender);
	CANHardwareInterface::start();

	CANMessageFrame fakeFrame;
	memset(&fakeFrame, 0, sizeof(CANMessageFrame));
	fakeFrame.identifier = 0x613;
	fakeFrame.isExtendedFrame = false;
	fakeFrame.dataLength = 1;
	fakeFrame.data[0] = 0x01;
	fakeFrame.channel = 0;

	CANMessageFrame receiveFrame;
	memset(&receiveFrame, 0, sizeof(CANMessageFrame));

	int messageCount = 0;
	std::function<void(const CANMessageFrame &)> sendCallback = [&messageCount](const CANMessageFrame &frame) {
		messageCount += 1;

		EXPECT_EQ(frame.identifier, 0x613);
		EXPECT_EQ(frame.isExtendedFrame, false);
		EXPECT_EQ(frame.dataLength, 1);
		EXPECT_EQ(frame.data[0], 0x01);
	};

	CANHardwareInterface::get_can_frame_transmitted_event_dispatcher().add_listener(sendCallback);

	isobus::send_can_message_frame_to_hardware(fakeFrame);

	auto future = std::async(std::launch::async, [&messageCount] { while (messageCount == 0 && CANHardwareInterface::is_running()); });
	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	CANHardwareInterface::stop();
}

TEST(HARDWARE_INTERFACE_TESTS, PeriodicUpdateEventListener)
{
	CANHardwareInterface::start();

	int updateCount = 0;
	std::function<void()> periodicCallback = [&updateCount]() {
		updateCount += 1;
	};

	CANHardwareInterface::get_periodic_update_event_dispatcher().add_listener(periodicCallback);

	auto future = std::async(std::launch::async, [&updateCount] { while (updateCount == 0 && CANHardwareInterface::is_running()); });
	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	CANHardwareInterface::stop();
}

TEST(HARDWARE_INTERFACE_TESTS, AddRemoveHardwareFrameHandler)
{
	//! @todo Implement this test
	// We probably want CANNetworkManager to not use the singleton pattern first
}

TEST(HARDWARE_INTERFACE_TESTS, PeriodicUpdateIntervalSetting)
{
	std::uint32_t lastUpdateTime = 0;
	std::uint32_t intervalTime = 0;
	std::function<void()> periodicCallback = [&]() {
		if (lastUpdateTime != 0)
		{
			intervalTime = isobus::SystemTiming::get_time_elapsed_ms(lastUpdateTime);
		}
		lastUpdateTime = isobus::SystemTiming::get_timestamp_ms();
	};

	CANHardwareInterface::get_periodic_update_event_dispatcher().add_listener(periodicCallback);

	CANHardwareInterface::set_periodic_update_interval(10);
	EXPECT_EQ(CANHardwareInterface::get_periodic_update_interval(), 10);

	CANHardwareInterface::start();
	std::future<void> future = std::async(std::launch::async, [&]() {
		while ((intervalTime == 0) &&
		       (intervalTime - CANHardwareInterface::get_periodic_update_interval() < 5) &&
		       (CANHardwareInterface::is_running()))
			;
	});
	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	CANHardwareInterface::set_periodic_update_interval(50);
	EXPECT_EQ(CANHardwareInterface::get_periodic_update_interval(), 50);

	EXPECT_TRUE(future.wait_for(std::chrono::seconds(5)) != std::future_status::timeout);

	CANHardwareInterface::stop();
}

TEST(HARDWARE_INTERFACE_TESTS, StopSetsStartedFalseInNonThreadingMode)
{
	// This test verifies that the started flag is properly set to false
	// when stop() is called, even when threading is disabled.
	// This addresses the bug where started remained true when CAN_STACK_DISABLE_THREADS is defined.

	auto device = std::make_shared<VirtualCANPlugin>();

	// Set up the hardware interface
	CANHardwareInterface::set_number_of_can_channels(1);
	CANHardwareInterface::assign_can_channel_frame_handler(0, device);

	// Verify initial state
	EXPECT_FALSE(CANHardwareInterface::is_running());

	// Start the interface
	CANHardwareInterface::start();
	EXPECT_TRUE(CANHardwareInterface::is_running());

	// Test that we CANNOT unassign frame handlers while running (this should fail)
	bool unassignWhileRunning = CANHardwareInterface::unassign_can_channel_frame_handler(0);
	EXPECT_FALSE(unassignWhileRunning); // Should fail because interface is running

	// Stop the interface - this should set started = false regardless of threading mode
	CANHardwareInterface::stop();

	EXPECT_FALSE(CANHardwareInterface::is_running());

	// Now we should be able to unassign frame handlers after stopping
	// (The frame handler was automatically unassigned during stop(), so this should return false
	// but NOT because of the started check - that was the original bug)
	bool unassignAfterStop = CANHardwareInterface::unassign_can_channel_frame_handler(0);

	// The frame handler was already unassigned during stop(), so this should return false
	// but NOT because of the started check (which was the original bug)
	EXPECT_FALSE(unassignAfterStop);

	// Verify the frame handler was actually unassigned
	EXPECT_EQ(nullptr, CANHardwareInterface::get_assigned_can_channel_frame_handler(0));

	// Test reinitialization - this should work properly now
	CANHardwareInterface::assign_can_channel_frame_handler(0, device);
	EXPECT_NE(nullptr, CANHardwareInterface::get_assigned_can_channel_frame_handler(0));

	// Start again to verify the system can be brought up and down multiple times
	CANHardwareInterface::start();
	EXPECT_TRUE(CANHardwareInterface::is_running());

	CANHardwareInterface::stop();
	EXPECT_FALSE(CANHardwareInterface::is_running());
}

TEST(HARDWARE_INTERFACE_TESTS, VerifyStartedFlagBehaviorInNonThreadingMode)
{
	// This test specifically verifies the started flag behavior
	// and can be used to demonstrate the fix works in non-threading mode

	auto device = std::make_shared<VirtualCANPlugin>();

	// Set up the hardware interface
	CANHardwareInterface::set_number_of_can_channels(1);
	CANHardwareInterface::assign_can_channel_frame_handler(0, device);

	// Verify initial state - started should be false
	EXPECT_FALSE(CANHardwareInterface::is_running());

	// Start the interface - started should become true
	CANHardwareInterface::start();
	EXPECT_TRUE(CANHardwareInterface::is_running());

	// This is the critical test: when threading is disabled,
	// the original bug would leave started = true after stop()
	// because stop_threads() is not called, and stop_threads()
	// was the only place that set started = false
	CANHardwareInterface::stop();

	// With the fix, started should be false regardless of threading mode
	EXPECT_FALSE(CANHardwareInterface::is_running());

	// The key test: unassign_can_channel_frame_handler checks if started is true
	// and returns false if it is. With the original bug, this would fail
	// in non-threading mode because started would still be true
	// Note: The frame handler was automatically unassigned during stop(), so this should return false
	// but NOT because of the started check (which was the original bug)
	EXPECT_FALSE(CANHardwareInterface::unassign_can_channel_frame_handler(0));

	// Clean up
	CANHardwareInterface::stop();
}

namespace
{
	// Driver de prueba: simula un bus sin otros nodos (no acepta tramas) hasta que se
	// habilita el envío. Guarda los identificadores que salieron, en orden.
	class BlockedBusPlugin : public CANHardwarePlugin
	{
	public:
		std::string get_name() const override
		{
			return "BlockedBus";
		}

		bool get_is_valid() const override
		{
			return true;
		}

		void close() override
		{
		}

		void open() override
		{
		}

		bool read_frame(CANMessageFrame &) override
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			return false;
		}

		bool write_frame(const CANMessageFrame &frame) override
		{
			if (!acceptFrames)
			{
				return false;
			}
			std::lock_guard<std::mutex> lock(writtenMutex);
			written.push_back(frame.identifier);
			return true;
		}

		std::vector<std::uint32_t> get_written()
		{
			std::lock_guard<std::mutex> lock(writtenMutex);
			return written;
		}

		std::atomic_bool acceptFrames = { false };

	private:
		std::mutex writtenMutex;
		std::vector<std::uint32_t> written;
	};

	// Reloj falso seguro entre hilos: el hilo de actualización lo lee mientras la prueba lo avanza.
	class AtomicTimeSource : public TimeSource
	{
	public:
		std::uint32_t get_current_time_ms() const override
		{
			return static_cast<std::uint32_t>(nowUs.load() / 1000U);
		}

		std::uint64_t get_current_time_us() const override
		{
			return nowUs.load();
		}

		void advance_ms(std::uint32_t ms)
		{
			nowUs += static_cast<std::uint64_t>(ms) * 1000U;
		}

	private:
		std::atomic<std::uint64_t> nowUs = { 10000000 };
	};

	// Instala el reloj falso y un canal con el driver de prueba; deja todo como estaba al salir.
	class BlockedBusScope
	{
	public:
		explicit BlockedBusScope(std::size_t queueCapacity = 40) :
		  device(std::make_shared<BlockedBusPlugin>())
		{
			SystemTiming::override_time_source(&timeSource);
			CANHardwareInterface::set_number_of_can_channels(0);
			CANHardwareInterface::set_number_of_can_channels(1, queueCapacity);
			CANHardwareInterface::assign_can_channel_frame_handler(0, device);
			CANHardwareInterface::start();
		}

		~BlockedBusScope()
		{
			CANHardwareInterface::stop();
			CANHardwareInterface::set_number_of_can_channels(0);
			CANHardwareInterface::set_number_of_can_channels(1);
			SystemTiming::override_time_source(nullptr);
		}

		AtomicTimeSource timeSource;
		std::shared_ptr<BlockedBusPlugin> device;
	};

	bool send_frame(std::uint32_t identifier)
	{
		CANMessageFrame frame;
		memset(&frame, 0, sizeof(CANMessageFrame));
		frame.identifier = identifier;
		frame.isExtendedFrame = true;
		frame.dataLength = 1;
		frame.channel = 0;
		return isobus::send_can_message_frame_to_hardware(frame);
	}

	bool wait_for_written(BlockedBusPlugin &device, std::size_t count)
	{
		for (int i = 0; i < 2000; i++)
		{
			if (device.get_written().size() >= count)
			{
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	}

	// Deja correr varias actualizaciones (una cada 4 ms como máximo).
	void let_update_thread_run()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
}

TEST(HARDWARE_INTERFACE_TESTS, FrameBlockedLessThanMaxAgeIsNotLost)
{
	// Funcionamiento normal: si el bus no acepta tramas por menos de un segundo, no se pierde nada.
	BlockedBusScope scope;

	EXPECT_TRUE(send_frame(1));
	EXPECT_TRUE(send_frame(2));
	EXPECT_TRUE(send_frame(3));

	scope.timeSource.advance_ms(999);
	let_update_thread_run();
	EXPECT_TRUE(scope.device->get_written().empty());

	scope.device->acceptFrames = true;
	EXPECT_TRUE(wait_for_written(*scope.device, 3));
	EXPECT_EQ(scope.device->get_written(), (std::vector<std::uint32_t>{ 1, 2, 3 }));
}

TEST(HARDWARE_INTERFACE_TESTS, FrameBlockedForMaxAgeIsDiscarded)
{
	// Sin otros nodos: lo que no sale en un segundo se descarta y lo nuevo sale apenas vuelve el bus.
	BlockedBusScope scope;

	EXPECT_TRUE(send_frame(1));
	EXPECT_TRUE(send_frame(2));

	scope.timeSource.advance_ms(1000);
	let_update_thread_run();

	scope.device->acceptFrames = true;
	EXPECT_TRUE(send_frame(3));
	EXPECT_TRUE(wait_for_written(*scope.device, 1));
	let_update_thread_run();
	EXPECT_EQ(scope.device->get_written(), (std::vector<std::uint32_t>{ 3 }));
}

TEST(HARDWARE_INTERFACE_TESTS, TransmitQueueDoesNotStayFullWhileBusIsBlocked)
{
	// Sin otros nodos la cola se llena; al vencer las tramas viejas vuelve a aceptar nuevas.
	constexpr std::size_t QUEUE_CAPACITY = 5;
	BlockedBusScope scope(QUEUE_CAPACITY);

	// La cola circular guarda una trama menos que su capacidad.
	for (std::uint32_t i = 0; i < QUEUE_CAPACITY - 1; i++)
	{
		EXPECT_TRUE(send_frame(i));
	}
	EXPECT_FALSE(send_frame(100));

	scope.timeSource.advance_ms(1000);
	let_update_thread_run();
	EXPECT_TRUE(send_frame(101));

	scope.device->acceptFrames = true;
	EXPECT_TRUE(wait_for_written(*scope.device, 1));
	let_update_thread_run();
	EXPECT_EQ(scope.device->get_written(), (std::vector<std::uint32_t>{ 101 }));
}
