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

#include "ui_police_scanner.hpp"

#include "baseband_api.hpp"
#include "file_path.hpp"
#include "portapack.hpp"
#include "string_format.hpp"
#include "ui_fileman.hpp"
#include "ui_freqman.hpp"
#include "audio.hpp"
#include "event_m0.hpp"

using namespace portapack;

namespace ui {

/* ------------------------------------------------------------------ *
 *  Built-in fallback frequency table                                  *
 *  Common US VHF/UHF public-safety channels (NFM 16k)                *
 * ------------------------------------------------------------------ */
static const std::vector<std::pair<rf::Frequency, const char*>> FALLBACK_FREQS = {
    // VHF Lo Band — federal / military interop
    // Glades Co (Moore Haven) — conventional, unencrypted
    {158'775'000LL, "Glades Fire"},
    {159'420'000LL, "Glades EMS"},
    // Martin Co (Stuart) — fire paging in clear
    {154'010'000LL, "Martin Fire Page"},
    {462'975'000LL, "Martin EMS Alert"},
    // FL statewide interop
    {154'280'000LL, "FL Fire Mutual Aid"},
    {154'950'000LL, "FL LE Emergency"},
    {460'275'000LL, "FL LE UHF"},
};

/* ================================================================== *
 *  PoliceScannerThread                                                 *
 * ================================================================== */

PoliceScannerThread::PoliceScannerThread(std::vector<rf::Frequency> frequency_list)
    : frequency_list_{std::move(frequency_list)} {
    create_thread();
}

PoliceScannerThread::~PoliceScannerThread() {
    stop();
}

void PoliceScannerThread::create_thread() {
    thread_ = chThdCreateFromHeap(NULL, 1024, NORMALPRIO + 10, PoliceScannerThread::static_fn, this);
}

void PoliceScannerThread::stop() {
    if (thread_) {
        chThdTerminate(thread_);
        chThdWait(thread_);
        thread_ = nullptr;
    }
}

void PoliceScannerThread::set_scanning(bool v) {
    scanning_ = v;
}

bool PoliceScannerThread::is_scanning() const {
    return scanning_;
}

void PoliceScannerThread::set_freq_lock(uint32_t v) {
    freq_lock_ = v;
}

uint32_t PoliceScannerThread::get_freq_lock() const {
    return freq_lock_;
}

void PoliceScannerThread::set_index_stepper(int32_t v) {
    index_stepper_ = v;
}

void PoliceScannerThread::set_direction(bool fwd) {
    if (fwd_ != fwd) {
        fwd_ = fwd;
        chThdSleepMilliseconds(300);  // pause on direction reversal
    }
}

msg_t PoliceScannerThread::static_fn(void* arg) {
    auto* obj = static_cast<PoliceScannerThread*>(arg);
    obj->run();
    return 0;
}

void PoliceScannerThread::run() {
    if (frequency_list_.empty())
        return;

    RetuneMessage message{};
    const int32_t size = static_cast<int32_t>(frequency_list_.size());
    int32_t index = fwd_ ? size : 0;  // force wrap on first pass

    while (!chThdShouldTerminate()) {
        const bool force_step = (index_stepper_ != 0);
        const int32_t step = force_step ? index_stepper_ : (fwd_ ? 1 : -1);

        if (scanning_ || force_step) {
            if ((freq_lock_ == 0) || force_step) {
                index += step;
                if (index >= size)
                    index = 0;
                else if (index < 0)
                    index = size - 1;

                if (force_step)
                    index_stepper_ = 0;

                receiver_model.set_target_frequency(frequency_list_[index]);
            }

            message.freq = frequency_list_[index];
            message.range = static_cast<uint32_t>(index);
            EventDispatcher::send_message(message);
        }

        chThdSleepMilliseconds(POLICE_SLEEP_MS);
    }
}

/* ================================================================== *
 *  PoliceScannerView                                                  *
 * ================================================================== */

PoliceScannerView::PoliceScannerView(NavigationView& nav)
    : nav_{nav} {
    add_children({
        &labels,
        &field_lna,
        &field_vga,
        &field_rf_amp,
        &field_volume,
        &field_squelch,
        &field_browse_wait,
        &field_lock_wait,
        &big_display,
        &text_desc,
        &field_current_index,
        &text_max_index,
        &rssi,
        &button_load,
        &button_clear,
        &button_prev,
        &button_pause,
        &button_next,
        &button_dir,
        &button_audio_app,
        &button_hold,
        &text_status,
    });

    // --- Squelch ---
    field_squelch.set_value(squelch);
    field_squelch.on_change = [this](int32_t v) {
        squelch = v;
    };

    // --- Browse / lock wait ---
    field_browse_wait.set_value(static_cast<int32_t>(browse_wait));
    field_browse_wait.on_change = [this](int32_t v) {
        browse_wait = static_cast<uint32_t>(v);
    };

    field_lock_wait.set_value(static_cast<int32_t>(lock_wait));
    field_lock_wait.on_change = [this](int32_t v) {
        lock_wait = static_cast<uint32_t>(v);
    };

    // --- Load freqman file ---
    button_load.on_select = [this](Button&) {
        auto open_view = nav_.push<FileLoadView>(".TXT");
        open_view->push_dir(freqman_dir);
        open_view->on_changed = [this](std::filesystem::path new_file_path) {
            const auto prefix = ("/" / freqman_dir).native();
            if (new_file_path.native().find(prefix) == 0) {
                scan_pause();
                // Strip path and extension to get stem
                auto stem = new_file_path.stem().string();
                // Convert wide to narrow
                freqman_file = stem;
                load_frequencies(stem);
            } else {
                nav_.display_modal("LOAD ERROR", "File must be inside\nFREQMAN directory.");
            }
        };
    };

    // --- Clear in-memory list ---
    button_clear.on_select = [this](Button&) {
        if (scan_thread) {
            scan_thread->stop();
            entries.clear();
            show_channel_count();
            field_current_index.set_text("");
            text_desc.set("List cleared");
            text_status.set("Cleared. Load a file or use defaults.");
        }
    };

    // --- PREV / NEXT manual step ---
    button_prev.on_select = [this](Button&) {
        if (scan_thread) scan_thread->set_index_stepper(-1);
    };

    button_next.on_select = [this](Button&) {
        if (scan_thread) scan_thread->set_index_stepper(1);
    };

    // --- Pause / Resume ---
    button_pause.on_select = [this](ButtonWithEncoder&) {
        if (userpause) {
            user_resume();
        } else {
            scan_pause();
            button_pause.set_text("<RESUME>");
            userpause = true;
        }
    };
    button_pause.on_change = [this]() {
        // Rotary encoder steps through channels while paused
        if (scan_thread) {
            auto delta = button_pause.get_encoder_delta();
            scan_thread->set_index_stepper(delta > 0 ? 1 : -1);
        }
        button_pause.set_encoder_delta(0);
    };

    // --- Direction toggle ---
    button_dir.on_select = [this](Button&) {
        fwd = !fwd;
        if (scan_thread) scan_thread->set_direction(fwd);
        if (userpause) user_resume();
        button_dir.set_text(fwd ? "REVERSE" : "FORWARD");
        update_big_display(0);  // back to grey
    };

    // --- Open Audio RX app (stays on current frequency) ---
    button_audio_app.on_select = [this](Button&) {
        if (scan_thread) scan_thread->stop();
        auto settings = receiver_model.settings();
        nav_.replace<AnalogAudioView>(settings);
    };

    // --- HOLD: pause scan and stay on this channel ---
    button_hold.on_select = [this](Button&) {
        if (!userpause) {
            scan_pause();
            button_pause.set_text("<RESUME>");
            userpause = true;
            text_status.set("HOLD - press RESUME to continue");
        } else {
            user_resume();
        }
    };

    // Start NFM baseband and try to load POLICE.TXT
    baseband::run_image(portapack::spi_flash::image_tag_nfm_audio);
    receiver_model.set_modulation(ReceiverModel::Mode::NarrowbandFMAudio);
    receiver_model.set_nbfm_configuration(2);  // 16 kHz bandwidth
    receiver_model.set_sampling_rate(3'072'000);
    receiver_model.set_baseband_bandwidth(1'750'000);
    receiver_model.set_squelch_level(0);  // squelch handled in app
    receiver_model.enable();

    load_frequencies(DEFAULT_FREQMAN_FILE);
}

PoliceScannerView::~PoliceScannerView() {
    scan_thread.reset();
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void PoliceScannerView::focus() {
    button_load.focus();
}

// ------------------------------------------------------------------ //
//  Helpers                                                            //
// ------------------------------------------------------------------ //

void PoliceScannerView::load_frequencies(const std::string& stem) {
    entries.clear();

    freqman_db db{};
    freqman_load_options opts{
        .load_freqs = true,
        .load_ranges = false,
        .load_hamradios = false,
        .load_repeaters = false};

    if (load_freqman_file(stem, db, opts) && !db.empty()) {
        for (auto& entry : db) {
            if (entry && entry->type == freqman_type::Single) {
                entries.push_back({entry->frequency_a, entry->description});
            }
        }
        text_status.set("Loaded: " + stem + " (" + to_string_dec_uint(entries.size()) + " ch)");
    } else {
        // Fall back to built-in table
        load_fallback_frequencies();
    }

    show_channel_count();

    if (!entries.empty())
        restart_scan();
}

void PoliceScannerView::load_fallback_frequencies() {
    entries.clear();
    for (auto& [freq, desc] : FALLBACK_FREQS) {
        entries.push_back({freq, desc});
    }
    text_status.set("Using built-in US defaults (" +
                    to_string_dec_uint(entries.size()) + " ch)");
}

void PoliceScannerView::start_scan_thread() {
    if (entries.empty()) return;

    std::vector<rf::Frequency> freq_list;
    freq_list.reserve(entries.size());
    for (auto& e : entries)
        freq_list.push_back(e.freq);

    scan_thread = std::make_unique<PoliceScannerThread>(std::move(freq_list));
    scan_thread->set_direction(fwd);
}

void PoliceScannerView::restart_scan() {
    scan_thread.reset();
    browse_timer = 0;
    lock_timer = 0;
    update_big_display(0);
    start_scan_thread();
}

void PoliceScannerView::scan_pause() {
    if (scan_thread && scan_thread->is_scanning()) {
        scan_thread->set_freq_lock(0);
        scan_thread->set_scanning(false);
    }
    audio::output::stop();
}

void PoliceScannerView::scan_resume() {
    if (scan_thread && !scan_thread->is_scanning()) {
        scan_thread->set_freq_lock(0);
        scan_thread->set_scanning(true);
    }
    audio::output::start();
    update_big_display(0);
}

void PoliceScannerView::user_resume() {
    userpause = false;
    button_pause.set_text("<PAUSE>");
    scan_resume();
    browse_timer = browse_wait;  // restart browse timer
}

void PoliceScannerView::update_big_display(int32_t color) {
    if (color != -1)
        display_color = color;

    switch (display_color) {
        case 0:  // grey — scanning, no signal
            big_display.set_style(Theme::getInstance()->fg_medium);
            break;
        case 1:  // yellow — signal detected, verifying
            big_display.set_style(Theme::getInstance()->fg_yellow);
            break;
        case 2:  // green — locked on signal
            big_display.set_style(Theme::getInstance()->fg_green);
            break;
        default:
            break;
    }

    // Update frequency shown even if color unchanged
    if (current_frequency != display_freq) {
        display_freq = current_frequency;
        big_display.set(display_freq);
    }
}

void PoliceScannerView::show_channel_count() {
    if (entries.empty()) {
        field_current_index.set_text("---");
        text_max_index.set("/ 0");
    } else {
        text_max_index.set("/ " + to_string_dec_uint(entries.size()));
    }
}

// ------------------------------------------------------------------ //
//  Message callbacks                                                  //
// ------------------------------------------------------------------ //

/* Called by the scan thread each time it changes frequency.
 * Updates the display and description label. */
void PoliceScannerView::on_retune(int64_t freq, uint32_t idx) {
    current_frequency = freq;
    current_index = idx;

    if (!scan_thread) return;

    switch (scan_thread->get_freq_lock()) {
        case 0:
            update_big_display(0);  // grey
            break;
        case 1:
            update_big_display(1);  // yellow — just found signal
            break;
        case POLICE_LOCK_CYCLES:
            update_big_display(2);  // green — fully locked
            break;
        default:
            update_big_display(-1);  // refresh freq but keep color
            break;
    }

    // Update channel label
    if (idx < entries.size()) {
        const auto& desc = entries[idx].description;
        text_desc.set(desc.empty() ? freqman_file : desc);
        field_current_index.set_text(to_string_dec_uint(idx + 1, 3));
    }
}

/* Called by the baseband processor every ~50 ms with current RSSI.
 * Implements the squelch / lock state machine. */
void PoliceScannerView::on_statistics_update(const ChannelStatistics& statistics) {
    if (!scan_thread) return;

    const int32_t db = statistics.max_db;

    if (!scan_thread->is_scanning() && !userpause) {
        // Scanner is in automatic lock-wait mode
        if (db > squelch) {
            // Signal still present — reset timeout
            lock_timer = lock_wait * (1000 / POLICE_SLEEP_MS);
        } else {
            // Signal gone — count down
            if (lock_timer > 0) {
                --lock_timer;
            } else {
                // Timeout expired, resume scanning
                scan_resume();
                text_status.set("SCANNING");
            }
        }
        return;
    }

    if (!scan_thread->is_scanning())
        return;  // user-paused

    // Scanner is running — check for signal above squelch
    if (db > squelch) {
        const uint32_t lock = scan_thread->get_freq_lock();
        scan_thread->set_freq_lock(lock + 1);

        if (lock == 0) {
            // First detection — start verifying
            update_big_display(1);
            text_status.set("Signal detected...");
        }

        if (lock >= POLICE_LOCK_CYCLES) {
            // Confirmed — stop scanner and play audio
            scan_thread->set_scanning(false);
            audio::output::start();
            lock_timer = lock_wait * (1000 / POLICE_SLEEP_MS);
            browse_timer = browse_wait * (1000 / POLICE_SLEEP_MS);
            update_big_display(2);

            if (current_index < entries.size())
                text_status.set("LOCKED: " + entries[current_index].description);
            else
                text_status.set("LOCKED");
        }
    } else {
        // No signal — reset lock counter and show browsing timer
        if (scan_thread->get_freq_lock() > 0) {
            scan_thread->set_freq_lock(0);
            update_big_display(0);
        }
        if (browse_timer > 0)
            --browse_timer;
    }
}

}  // namespace ui
