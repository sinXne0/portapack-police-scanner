/*
 * Police Scanner App for PortaPack HackRF
 *
 * Scans police, fire, and emergency frequencies using NFM demodulation.
 * Loads frequency lists from FREQMAN/POLICE.TXT on SD card; falls back
 * to built-in US common public-safety frequencies when no file is found.
 *
 * This file is part of PortaPack.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2, or (at your option)
 * any later version.
 */

#ifndef __UI_POLICE_SCANNER_H__
#define __UI_POLICE_SCANNER_H__

#include "ui_widget.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "ui_rssi.hpp"
#include "ui_freq_field.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file.hpp"
#include "freqman.hpp"
#include "freqman_db.hpp"
#include "app_settings.hpp"
#include "radio_state.hpp"
#include "receiver_model.hpp"
#include "string_format.hpp"
#include "analog_audio_app.hpp"

#include <string>
#include <memory>
#include <vector>

namespace ui {

// Number of 50 ms cycles needed to confirm a signal lock
#define POLICE_LOCK_CYCLES 8
// Milliseconds the scan thread sleeps between frequency steps
#define POLICE_SLEEP_MS 50

struct police_entry_t {
    rf::Frequency freq;
    std::string description;
};

/* Background RTOS thread: cycles through frequency list at POLICE_SLEEP_MS
 * intervals. When freq_lock > 0 the thread stays on the current frequency
 * so on_statistics_update() can verify the signal before playing audio. */
class PoliceScannerThread {
   public:
    explicit PoliceScannerThread(std::vector<rf::Frequency> frequency_list);
    ~PoliceScannerThread();

    void set_scanning(bool v);
    bool is_scanning() const;

    void set_freq_lock(uint32_t v);
    uint32_t get_freq_lock() const;

    void set_index_stepper(int32_t v);
    void set_direction(bool fwd);

    void stop();

    PoliceScannerThread(const PoliceScannerThread&) = delete;
    PoliceScannerThread& operator=(const PoliceScannerThread&) = delete;

   private:
    std::vector<rf::Frequency> frequency_list_{};
    Thread* thread_{nullptr};

    volatile bool scanning_{true};
    volatile bool fwd_{true};
    volatile uint32_t freq_lock_{0};
    volatile int32_t index_stepper_{0};

    static msg_t static_fn(void* arg);
    void run();
    void create_thread();
};

/* ------------------------------------------------------------------ *
 *  Main view                                                          *
 * ------------------------------------------------------------------ */
class PoliceScannerView : public View {
   public:
    explicit PoliceScannerView(NavigationView& nav);
    ~PoliceScannerView() override;

    void focus() override;
    std::string title() const override { return "Police Scan"; }

   private:
    static constexpr const char* DEFAULT_FREQMAN_FILE = "POLICE";

    NavigationView& nav_;
    RxRadioState radio_state_{};

    // Persisted settings
    int32_t squelch{-30};
    uint32_t browse_wait{5};
    uint32_t lock_wait{2};
    std::string freqman_file{DEFAULT_FREQMAN_FILE};

    app_settings::SettingsManager settings_{
        "rx_police_scanner"sv,
        app_settings::Mode::RX,
        {
            {"squelch"sv, &squelch},
            {"browse_wait"sv, &browse_wait},
            {"lock_wait"sv, &lock_wait},
            {"file"sv, &freqman_file},
        }};

    // Scan state
    std::vector<police_entry_t> entries{};
    std::unique_ptr<PoliceScannerThread> scan_thread{};
    uint32_t current_index{0};
    rf::Frequency current_frequency{0};
    bool userpause{false};
    bool fwd{true};

    // Browse / lock timers (units: POLICE_SLEEP_MS calls via statistics)
    uint32_t browse_timer{0};
    uint32_t lock_timer{0};

    // Big-display color state (0=grey, 1=yellow, 2=green)
    int32_t display_color{-1};
    rf::Frequency display_freq{0};

    // ---- helpers ----
    void load_frequencies(const std::string& stem);
    void load_fallback_frequencies();
    void start_scan_thread();
    void restart_scan();
    void scan_pause();
    void scan_resume();
    void user_resume();
    void update_big_display(int32_t color);
    void show_channel_count();
    void on_statistics_update(const ChannelStatistics& statistics);
    void on_retune(int64_t freq, uint32_t idx);

    // ---- UI widgets ----

    Labels labels{
        {{UI_POS_X(0), UI_POS_Y(0)}, "LNA:   VGA:   AMP:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X_RIGHT(6), UI_POS_Y(0)}, "VOL:", Theme::getInstance()->fg_light->foreground},
        {{UI_POS_X(0), UI_POS_Y(1)}, "SQ:    Wsa:  Wsl:", Theme::getInstance()->fg_light->foreground},
    };

    LNAGainField field_lna{
        {UI_POS_X(4), UI_POS_Y(0)}};

    VGAGainField field_vga{
        {UI_POS_X(11), UI_POS_Y(0)}};

    RFAmpField field_rf_amp{
        {UI_POS_X(18), UI_POS_Y(0)}};

    AudioVolumeField field_volume{
        {UI_POS_X_RIGHT(2), UI_POS_Y(0)}};

    NumberField field_squelch{
        {UI_POS_X(3), UI_POS_Y(1)},
        4,
        {-99, 10},
        1,
        ' '};

    NumberField field_browse_wait{
        {UI_POS_X(12), UI_POS_Y(1)},
        2,
        {0, 99},
        1,
        ' '};

    NumberField field_lock_wait{
        {UI_POS_X(18), UI_POS_Y(1)},
        2,
        {0, 99},
        1,
        ' '};

    // Large frequency display — rows 2..4
    BigFrequency big_display{
        {0, UI_POS_Y(2), UI_POS_MAXWIDTH, UI_POS_HEIGHT(3)},
        0};

    // Channel description — row 5
    Text text_desc{
        {UI_POS_X(0), UI_POS_Y(5), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)},
        ""};

    // Current index and total — row 6
    TextField field_current_index{
        {UI_POS_X(0), UI_POS_Y(6), UI_POS_WIDTH(4), UI_POS_HEIGHT(1)},
        ""};

    Text text_max_index{
        {UI_POS_X(4), UI_POS_Y(6), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)},
        ""};

    // RSSI bar — row 7
    RSSI rssi{
        {UI_POS_X(0), UI_POS_Y(7), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)}};

    // Frequency file controls — row 8
    Button button_load{
        {UI_POS_X(0), UI_POS_Y(8), UI_POS_WIDTH(14), UI_POS_HEIGHT(1)},
        "LOAD FILE"};

    Button button_clear{
        {UI_POS_X(15), UI_POS_Y(8), UI_POS_WIDTH(15), UI_POS_HEIGHT(1)},
        "CLEAR"};

    // Scan navigation row — row 9
    Button button_prev{
        {UI_POS_X(0), UI_POS_Y(9), UI_POS_WIDTH(8), UI_POS_HEIGHT(1)},
        "<<PREV"};

    ButtonWithEncoder button_pause{
        {UI_POS_X(9), UI_POS_Y(9), UI_POS_WIDTH(12), UI_POS_HEIGHT(1)},
        "<PAUSE>"};

    Button button_next{
        {UI_POS_X(22), UI_POS_Y(9), UI_POS_WIDTH(8), UI_POS_HEIGHT(1)},
        "NEXT>>"};

    // Mode / direction row — row 10
    Button button_dir{
        {UI_POS_X(0), UI_POS_Y(10), UI_POS_WIDTH(10), UI_POS_HEIGHT(1)},
        "REVERSE"};

    Button button_audio_app{
        {UI_POS_X(11), UI_POS_Y(10), UI_POS_WIDTH(10), UI_POS_HEIGHT(1)},
        "AUDIO"};

    Button button_hold{
        {UI_POS_X(22), UI_POS_Y(10), UI_POS_WIDTH(8), UI_POS_HEIGHT(1)},
        "HOLD"};

    // Status text — row 11
    Text text_status{
        {UI_POS_X(0), UI_POS_Y(11), UI_POS_MAXWIDTH, UI_POS_HEIGHT(1)},
        ""};

    // ---- message handlers ----
    MessageHandlerRegistration message_handler_stats{
        Message::ID::ChannelStatistics,
        [this](const Message* const p) {
            const auto* msg = static_cast<const ChannelStatisticsMessage*>(p);
            this->on_statistics_update(msg->statistics);
        }};

    MessageHandlerRegistration message_handler_retune{
        Message::ID::Retune,
        [this](const Message* const p) {
            const auto* msg = static_cast<const RetuneMessage*>(p);
            this->on_retune(msg->freq, msg->range);
        }};
};

}  // namespace ui

#endif /* __UI_POLICE_SCANNER_H__ */
