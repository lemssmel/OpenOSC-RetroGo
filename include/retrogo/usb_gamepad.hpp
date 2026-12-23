#pragma once
#include <cstdint>

// Minimal USB host for a single HID gamepad on the STM32H7B0's OTG1 (embedded FS PHY).
//
// - No hub, one device at a time, only Retrolink/DragonRise 0079:0011.
// - Everything except interrupt handling runs from the main loop via poll().
// - The gamepad can be plugged in and out at any time. keys() is 0 while no
//   working gamepad is attached.
// - Started only in Retro-Go. stop() leaves the USB core off the way
//   UsbCore::powerOff() does, so OpenOSC takes over from a known state.

namespace retrogo {

class UsbGamepad {
public:
    enum class State : uint8_t {
        Off,          // Host not started
        Idle,         // Waiting for a device to attach
        Settle,       // Attached, waiting 200 ms before the port reset (USB 2.0, 7.1.7.3)
        Resetting,    // Port reset in progress, waiting for the port to be enabled
        Enumerating,  // Control transfers: descriptors, address, configuration
        Running,      // Reading reports from the interrupt endpoint
        Ignored,      // Wrong device or repeated failures. Waiting for a detach.
        Failed,       // Temporary failure. Retried after one second.
    };

    bool start();
    void stop();
    void poll(uint32_t now);

    uint32_t keys() const { return state_ == State::Running ? keys_ : 0; }
    State state() const { return state_; }

    // Called from OTG_HS_IRQHandler.
    static void irq();

private:
    enum class Step : uint8_t { DeviceHeader, SetAddress, Device, ConfigHeader, Config, SetConfig };
    enum class Phase : uint8_t { Setup, Data, Status, Done };

    void toIdle();
    void fail(uint32_t now);
    void openControl();
    void beginStep(Step step, uint32_t now);
    void stepDone(uint32_t now);
    void runControl(uint32_t now);
    void runInterrupt(uint32_t now);
    void submitStatus();

    State state_ = State::Off;
    Step step_ = Step::DeviceHeader;
    Phase phase_ = Phase::Setup;

    uint32_t since_ = 0;        // When the current state/step started
    uint32_t lastPoll_ = 0;
    uint32_t submittedAt_ = 0;
    uint32_t waitUntil_ = 0;    // Recovery pause after SET_ADDRESS
    uint32_t keys_ = 0;

    uint8_t speed_ = 0;         // HCD_DEVICE_SPEED_*
    uint8_t address_ = 0;
    uint8_t maxPacket0_ = 8;
    uint8_t endpoint_ = 0;
    uint8_t interval_ = 10;
    uint16_t maxPacket_ = 8;
    uint8_t configValue_ = 1;
    uint16_t configLength_ = 9;

    uint8_t setup_[8]{};
    uint16_t requested_ = 0;    // Data stage length (0 = no data stage)
    uint16_t received_ = 0;
    uint8_t retries_ = 0;       // Current control transfer
    uint8_t failures_ = 0;      // Consecutive failed enumerations
    uint8_t interruptErrors_ = 0;
    bool busy_ = false;         // Interrupt request outstanding

    alignas(4) uint8_t buffer_[64]{};
    alignas(4) uint8_t report_[64]{};
    alignas(4) uint8_t empty_[4]{};
};

} // namespace retrogo
