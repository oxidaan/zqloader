// ==============================================================================
// PROJECT:         zqloader
// FILE:            loader_defaults.h
// DESCRIPTION:     Defaults for ZQ loader
//
// Copyright (c) 2024 Daan Scherft [Oxidaan]
// This project uses the MIT license. See LICENSE.txt for details.
// ==============================================================================


#pragma once
#include "spectrum_consts.h"      // spectrum::spectrum_clock

namespace loader_tstates
{
// T-states. Values depend only on z80 code. See zqloader.z80asm
constexpr int wait_for_edge_loop_duration  = 40;    // Polling loop duration    (wait_for_edge_loop2)
constexpr int bit_loop_duration            = 91;    // Bit loop duration        (next_bit)
constexpr int byte_loop_loop_duration      = 155;   // Byte loop duration       (next_byte)
constexpr int end_of_byte_delay            = byte_loop_loop_duration - bit_loop_duration ;   // Extra delay at end of byte (store/crc etc)
#ifndef DO_COMRESS_PAIRS
constexpr int decompression_loop           = 72;    // min 65; realistic 72; decompresion loop speed tstates/byte
#else
constexpr int decompression_loop           = 72+15; // decompresion loop speed tstates/byte
#endif
constexpr int ldir_speed                   = spectrum::spectrum_clock / (21 * 1024);         // 21=ldir tstates. kb / second
}


namespace loader_defaults
{
constexpr double wanted_zero_cyclii        = 1.0;
constexpr int zero_max                     = 3;   // max #INs to see a zero.  Minimal 1 (needs at least one IN to see edge) (old: 4->3) aka ZERO_MAX
                                                  // must be > wanted_zero_cyclii   (eg >= 2)
constexpr double wanted_one_cyclii         = 4.5; // must be > zero_max

constexpr int bit_loop_max                 = 100; // max #INs before timeout. when 0 dont set (so keep defaults at zqloader.z80asm) (old: 12)

constexpr int zero_duration                = loader_tstates::bit_loop_duration + int((wanted_zero_cyclii - 1.0) * loader_tstates::wait_for_edge_loop_duration);  // bit_loop ; 81 -> 91;  // @@ see zqloader.asm (old: 118)
constexpr int one_duration                 = loader_tstates::bit_loop_duration + int((wanted_one_cyclii  - 1.0) * loader_tstates::wait_for_edge_loop_duration);// 241; //int(91 + 3.5 * 43); //250;  231 worked better with jsw3.z80!? (old: 293)

constexpr int end_of_byte_delay            = loader_tstates::end_of_byte_delay;  // 64, should not change

constexpr int io_init_value                = 0b00001010;            // Maybe set bit 7? see ***7)
constexpr int io_xor_value                 = 0b01000111;

constexpr int volume_left                  = 100;
constexpr int volume_right                 = 100;
constexpr uint32_t sample_rate             = 0;                 // 0 is device default (eg 48000hz)
constexpr bool catch_up                    = false;

constexpr CompressionType compression_type = CompressionType::automatic;

constexpr int decompression_speed          = spectrum::spectrum_clock / (loader_tstates::decompression_loop * 1024);   // kb / second

constexpr std::chrono::milliseconds initial_wait = 100ms;     // first wait after loading zqloader
}
