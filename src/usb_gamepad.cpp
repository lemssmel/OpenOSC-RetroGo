#include "retrogo/usb_gamepad.hpp"
#include "retrogo/gamepad.hpp"
#include "retrogo/usb_descriptors.hpp"
#include "openosc/platform/usb_core.hpp"

#include "stm32h7xx_hal.h"
#define HAL_HCD_MODULE_ENABLED
#include "stm32h7xx_hal_hcd.h"

namespace retrogo {
namespace {

HCD_HandleTypeDef hcd;

// Set from the interrupt, read and cleared in poll().
volatile bool portEnabled = false;
volatile bool disconnected = false;

constexpr uint8_t ChOut = 0;   // Control endpoint 0, OUT (SETUP and status stage)
constexpr uint8_t ChIn = 1;    // Control endpoint 0, IN (data stage)
constexpr uint8_t ChInt = 2;   // The gamepad's interrupt IN endpoint

constexpr uint8_t DeviceAddress = 1;
constexpr uint32_t SettleMs = 200;           // USB 2.0: at least 100 ms after attach
constexpr uint32_t EnableTimeoutMs = 500;
constexpr uint32_t ControlTimeoutMs = 500;
constexpr uint32_t SetAddressRecoveryMs = 10; // USB 2.0: at least 2 ms
constexpr uint32_t RetryDelayMs = 1000;
constexpr uint32_t InterruptStuckMs = 100;
constexpr uint8_t MaxControlRetries = 3;
constexpr uint8_t MaxFailures = 3;
constexpr uint8_t MaxInterruptErrors = 5;

constexpr uint8_t Out = 0, In = 1;
constexpr uint8_t TokenSetup = 0, TokenData = 1;

bool portConnected() {
    const uint32_t hprt = *reinterpret_cast<volatile uint32_t *>(USB1_OTG_HS_PERIPH_BASE + USB_OTG_HOST_PORT_BASE);
    return hprt & USB_OTG_HPRT_PCSTS;
}

// USB needs exactly 48 MHz. OpenOSC sets PLL3 (from the HSE crystal) to that
// (5 MHz x 96 / 10), and the LCD uses PLL3 too, so it is running here as well. This is
// still verified from the registers. Otherwise fall back to HSI48.
bool pll3QIs48MHz() {
    if (!(RCC->CR & RCC_CR_PLL3RDY) || !(RCC->PLLCFGR & RCC_PLLCFGR_DIVQ3EN)) return false;
    if ((RCC->PLLCKSELR & RCC_PLLCKSELR_PLLSRC) != RCC_PLLCKSELR_PLLSRC_HSE) return false;
    if (RCC->PLLCFGR & RCC_PLLCFGR_PLL3FRACEN) return false;
    const uint32_t m = (RCC->PLLCKSELR & RCC_PLLCKSELR_DIVM3) >> RCC_PLLCKSELR_DIVM3_Pos;
    const uint32_t n = ((RCC->PLL3DIVR & RCC_PLL3DIVR_N3) >> RCC_PLL3DIVR_N3_Pos) + 1;
    const uint32_t q = ((RCC->PLL3DIVR & RCC_PLL3DIVR_Q3) >> RCC_PLL3DIVR_Q3_Pos) + 1;
    if (m == 0) return false;
    const uint64_t hz = uint64_t(HSE_VALUE) / m * n / q;
    return hz == 48000000u && (uint64_t(HSE_VALUE) / m * n) % q == 0;
}

} // namespace

// ---------------------------------------------------------------------------
// HAL callbacks (C linkage, called by stm32h7xx_hal_hcd.c)

extern "C" void HAL_HCD_MspInit(HCD_HandleTypeDef *) {
    __HAL_RCC_USB_CONFIG(pll3QIs48MHz() ? RCC_USBCLKSOURCE_PLL3 : RCC_USBCLKSOURCE_HSI48);
    HAL_PWREx_EnableUSBVoltageDetector();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_FORCE_RESET();
    __DSB();
    __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();

    GPIO_InitTypeDef gpio{};
    gpio.Pin = GPIO_PIN_11 | GPIO_PIN_12;     // PA11 = D-, PA12 = D+
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF10_OTG1_HS;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_NVIC_SetPriority(OTG_HS_IRQn, 4, 0);   // Same priority as OpenOSC's PCD
    HAL_NVIC_EnableIRQ(OTG_HS_IRQn);
}

extern "C" void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *) { portEnabled = true; }
extern "C" void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *) { portEnabled = false; }
extern "C" void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *) { disconnected = true; portEnabled = false; }
extern "C" void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *) {}   // Attach is read directly from HPRT in poll()
extern "C" void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *) {}
extern "C" void HAL_HCD_HC_NotifyURBChange_Callback(HCD_HandleTypeDef *, uint8_t, HCD_URBStateTypeDef) {}

// ---------------------------------------------------------------------------

void UsbGamepad::irq() { HAL_HCD_IRQHandler(&hcd); }

bool UsbGamepad::start() {
    if (state_ != State::Off) return true;
    hcd = {};
    hcd.Instance = USB1_OTG_HS;
    hcd.Init.Host_channels = 16;
    hcd.Init.speed = HCD_SPEED_FULL;
    hcd.Init.dma_enable = DISABLE;            // Slave mode: no DMA or cache concerns
    hcd.Init.phy_itface = HCD_PHY_EMBEDDED;
    hcd.Init.Sof_enable = DISABLE;
    hcd.Init.low_power_enable = DISABLE;
    hcd.Init.vbus_sensing_enable = DISABLE;
    hcd.Init.use_external_vbus = DISABLE;

    // VDD33USB must be ready before the PHY is used (the same check OpenOSC does).
    HAL_PWREx_EnableUSBVoltageDetector();
    const uint32_t begin = HAL_GetTick();
    while (!(PWR->CR3 & PWR_CR3_USB33RDY))
        if (HAL_GetTick() - begin > 10) return false;

    portEnabled = false;
    disconnected = false;
    if (HAL_HCD_Init(&hcd) != HAL_OK || HAL_HCD_Start(&hcd) != HAL_OK) {
        openosc::UsbCore::powerOff();
        return false;
    }
    failures_ = 0;
    toIdle();
    return true;
}

void UsbGamepad::stop() {
    if (state_ == State::Off) return;
    HAL_HCD_Stop(&hcd);
    openosc::UsbCore::powerOff();   // Resets the core and disables its interrupt
    hcd = {};
    keys_ = 0;
    state_ = State::Off;
}

void UsbGamepad::toIdle() {
    keys_ = 0;
    busy_ = false;
    state_ = State::Idle;
}

void UsbGamepad::fail(uint32_t now) {
    // Halt channels that may be active before the next attempt reinitialises them.
    for (uint8_t ch = ChOut; ch <= ChInt; ++ch) HAL_HCD_HC_Halt(&hcd, ch);
    keys_ = 0;
    busy_ = false;
    since_ = now;
    state_ = ++failures_ >= MaxFailures ? State::Ignored : State::Failed;
}

void UsbGamepad::poll(uint32_t now) {
    if (state_ == State::Off) return;

    if (disconnected) {
        disconnected = false;
        failures_ = 0;
        toIdle();
    }
    // Safety net in case the disconnect interrupt is missed.
    if (state_ != State::Idle && !portConnected()) {
        failures_ = 0;
        toIdle();
    }

    switch (state_) {
    case State::Idle:
        if (portConnected()) {
            since_ = now;
            state_ = State::Settle;
        }
        break;
    case State::Settle:
        if (now - since_ >= SettleMs) {
            portEnabled = false;
            HAL_HCD_ResetPort(&hcd);   // Blocks ~110 ms (the HAL's own delays)
            since_ = now;
            state_ = State::Resetting;
        }
        break;
    case State::Resetting:
        if (portEnabled) {
            speed_ = uint8_t(HAL_HCD_GetCurrentSpeed(&hcd));
            address_ = 0;
            maxPacket0_ = 8;
            openControl();
            state_ = State::Enumerating;
            beginStep(Step::DeviceHeader, now);
        } else if (now - since_ >= EnableTimeoutMs) {
            fail(now);
        }
        break;
    case State::Enumerating:
        runControl(now);
        break;
    case State::Running:
        runInterrupt(now);
        break;
    case State::Failed:
        if (now - since_ >= RetryDelayMs) {
            since_ = now;
            state_ = State::Settle;
        }
        break;
    case State::Ignored:
    case State::Off:
        break;
    }
}

// ---------------------------------------------------------------------------
// Enumeration

void UsbGamepad::openControl() {
    HAL_HCD_HC_Init(&hcd, ChOut, 0x00, address_, speed_, EP_TYPE_CTRL, maxPacket0_);
    HAL_HCD_HC_Init(&hcd, ChIn, 0x80, address_, speed_, EP_TYPE_CTRL, maxPacket0_);
}

void UsbGamepad::beginStep(Step step, uint32_t now) {
    usb::Setup setup{};
    switch (step) {
    case Step::DeviceHeader: setup = usb::getDescriptor(usb::DescDevice, 8); break;
    case Step::SetAddress:   setup = usb::setAddress(DeviceAddress); break;
    case Step::Device:       setup = usb::getDescriptor(usb::DescDevice, 18); break;
    case Step::ConfigHeader: setup = usb::getDescriptor(usb::DescConfiguration, 9); break;
    case Step::Config:       setup = usb::getDescriptor(usb::DescConfiguration, configLength_); break;
    case Step::SetConfig:    setup = usb::setConfiguration(configValue_); break;
    }
    for (unsigned i = 0; i < sizeof setup_; ++i) setup_[i] = setup.bytes[i];
    requested_ = (setup_[0] & 0x80) ? usb::le16(setup_ + 6) : 0;
    received_ = 0;
    step_ = step;
    since_ = now;
    retries_ = 0;
    phase_ = Phase::Setup;
    HAL_HCD_HC_SubmitRequest(&hcd, ChOut, Out, EP_TYPE_CTRL, TokenSetup, setup_, 8, 0);
}

void UsbGamepad::submitStatus() {
    // The status stage runs opposite to the data stage, always DATA1 with zero bytes.
    if (requested_) HAL_HCD_HC_SubmitRequest(&hcd, ChOut, Out, EP_TYPE_CTRL, TokenData, empty_, 0, 0);
    else HAL_HCD_HC_SubmitRequest(&hcd, ChIn, In, EP_TYPE_CTRL, TokenData, empty_, 0, 0);
    phase_ = Phase::Status;
}

void UsbGamepad::runControl(uint32_t now) {
    if (waitUntil_ && int32_t(now - waitUntil_) < 0) return;
    if (waitUntil_) {
        waitUntil_ = 0;
        stepDone(now);
        return;
    }
    if (now - since_ >= ControlTimeoutMs) {
        fail(now);
        return;
    }

    auto retry = [&] {
        if (++retries_ > MaxControlRetries) { fail(now); return; }
        phase_ = Phase::Setup;
        HAL_HCD_HC_SubmitRequest(&hcd, ChOut, Out, EP_TYPE_CTRL, TokenSetup, setup_, 8, 0);
    };

    switch (phase_) {
    case Phase::Setup: {
        const auto urb = HAL_HCD_HC_GetURBState(&hcd, ChOut);
        if (urb == URB_DONE) {
            if (requested_) {
                const uint16_t length = requested_ <= sizeof buffer_ ? requested_ : sizeof buffer_;
                HAL_HCD_HC_SubmitRequest(&hcd, ChIn, In, EP_TYPE_CTRL, TokenData, buffer_, length, 0);
                phase_ = Phase::Data;
            } else {
                submitStatus();
            }
        } else if (urb == URB_ERROR || urb == URB_STALL || urb == URB_NOTREADY) {
            retry();
        }
        break;
    }
    case Phase::Data: {
        const auto urb = HAL_HCD_HC_GetURBState(&hcd, ChIn);
        if (urb == URB_DONE) {
            received_ = uint16_t(HAL_HCD_HC_GetXferCount(&hcd, ChIn));
            submitStatus();
        } else if (urb == URB_STALL) {
            fail(now);
        } else if (urb == URB_ERROR) {
            retry();
        }
        // URB_NOTREADY = NAK. The HAL re-enables the channel itself for control transfers.
        break;
    }
    case Phase::Status: {
        const uint8_t channel = requested_ ? ChOut : ChIn;
        const auto urb = HAL_HCD_HC_GetURBState(&hcd, channel);
        if (urb == URB_DONE) {
            phase_ = Phase::Done;
            if (step_ == Step::SetAddress) {
                waitUntil_ = (now + SetAddressRecoveryMs) | 1u;   // Never 0
                return;
            }
            stepDone(now);
        } else if (urb == URB_STALL) {
            fail(now);
        } else if (urb == URB_ERROR) {
            retry();
        } else if (urb == URB_NOTREADY && channel == ChOut) {
            HAL_HCD_HC_SubmitRequest(&hcd, ChOut, Out, EP_TYPE_CTRL, TokenData, empty_, 0, 0);
        }
        break;
    }
    case Phase::Done:
        break;
    }
}

void UsbGamepad::stepDone(uint32_t now) {
    switch (step_) {
    case Step::DeviceHeader: {
        usb::DeviceInfo info{};
        if (!usb::parseDevice(buffer_, received_, info)) { fail(now); return; }
        maxPacket0_ = info.maxPacket0;
        openControl();
        beginStep(Step::SetAddress, now);
        break;
    }
    case Step::SetAddress:
        address_ = DeviceAddress;
        openControl();
        beginStep(Step::Device, now);
        break;
    case Step::Device: {
        usb::DeviceInfo info{};
        if (!usb::parseDevice(buffer_, received_, info) || received_ < 12) { fail(now); return; }
        if (!usb::isGamepad(info)) {
            keys_ = 0;
            state_ = State::Ignored;   // Wrong device: leave it alone until it is detached
            return;
        }
        beginStep(Step::ConfigHeader, now);
        break;
    }
    case Step::ConfigHeader: {
        usb::ConfigInfo info{};
        if (!usb::parseConfigHeader(buffer_, received_, info)) { fail(now); return; }
        configValue_ = info.configurationValue;
        configLength_ = info.totalLength <= sizeof buffer_ ? info.totalLength : uint16_t(sizeof buffer_);
        beginStep(Step::Config, now);
        break;
    }
    case Step::Config: {
        usb::ConfigInfo info{};
        if (!usb::parseConfig(buffer_, received_, info) || info.maxPacket > sizeof report_) { fail(now); return; }
        configValue_ = info.configurationValue;
        endpoint_ = info.endpoint;
        maxPacket_ = info.maxPacket;
        interval_ = info.interval ? info.interval : 1;
        beginStep(Step::SetConfig, now);
        break;
    }
    case Step::SetConfig:
        HAL_HCD_HC_Init(&hcd, ChInt, endpoint_, address_, speed_, EP_TYPE_INTR, maxPacket_);
        failures_ = 0;
        interruptErrors_ = 0;
        busy_ = false;
        keys_ = 0;
        lastPoll_ = now - interval_;
        state_ = State::Running;
        break;
    }
}

// ---------------------------------------------------------------------------
// Running: read reports

void UsbGamepad::runInterrupt(uint32_t now) {
    if (!busy_) {
        if (now - lastPoll_ >= interval_) {
            HAL_HCD_HC_SubmitRequest(&hcd, ChInt, In, EP_TYPE_INTR, TokenData, report_, maxPacket_, 0);
            busy_ = true;
            lastPoll_ = now;
            submittedAt_ = now;
        }
        return;
    }
    switch (HAL_HCD_HC_GetURBState(&hcd, ChInt)) {
    case URB_DONE:
        keys_ = gamepad::translate(report_, HAL_HCD_HC_GetXferCount(&hcd, ChInt));
        interruptErrors_ = 0;
        busy_ = false;
        break;
    case URB_NOTREADY:     // NAK: nothing new, keep the last key state
        busy_ = false;
        break;
    case URB_ERROR:
    case URB_STALL:
        busy_ = false;
        if (++interruptErrors_ > MaxInterruptErrors) fail(now);
        break;
    default:
        if (now - submittedAt_ >= InterruptStuckMs) {   // Guard against a stuck channel
            HAL_HCD_HC_Halt(&hcd, ChInt);
            busy_ = false;
        }
        break;
    }
}

} // namespace retrogo
