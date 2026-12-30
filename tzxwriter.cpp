// ==============================================================================
// PROJECT:         zqloader
// FILE:            tzxloader.cpp
// DESCRIPTION:     Implementation of class TzxLoader.
//                  http://k1.spdns.de/Develop/Projects/zasm/Info/TZX%20format.html
//                  https://worldofspectrum.net/TZXformat.html
//              
// Copyright (c) 2026 Daan Scherft [Oxidaan]
//                    Fredrick Meunier (tzx write algorithm)
// This project uses the MIT license. See LICENSE.txt for details.
// ==============================================================================

// #define DEBUG_TZX
#include "tzxwriter.h"
#include "tzx_types.h"
#include "loadbinary.h"      // WriteBinary
#include <algorithm>
#include "spectrum_consts.h" // spectrum::tstate_one etc at IsPulserSpectrumData
#include <string>
#include <sstream>
#include <cmath>
#include <cstdint>
#include <utility>



inline void DebugLog(const std::string_view p_str)
{
    (void)p_str;
#ifdef DEBUG_TZX
    std::cout << p_str;
#endif
}

// Debugging only
inline void CheckGeneralizedDatablock(size_t p_databytes, std::streampos pos_start, std::streampos pos_end, const GeneralizedDataBlock &generalized_data_block)
{
    if(unsigned(pos_end - pos_start) != generalized_data_block.GetBlockLength(p_databytes) + sizeof( generalized_data_block.block_length ))
    {
        //std::stringstream ss;
        // ss << "TZX issues detected:" << pos_end << ' ' << pos_start << ' ' << pos_end - pos_start << ' ' << generalized_data_block.GetBlockLength(0) << ' ' << sizeof( generalized_data_block.block_length ) << std::endl;
        //throw std::runtime_error(ss.str());
        std::cout << "TZX issues detected:" << pos_end - pos_start << ' ' << generalized_data_block.GetBlockLength(p_databytes) + + sizeof( generalized_data_block.block_length ) << std::endl;
    }
}

// Is given (Tone)Pulser a leader tone? (aka pilot tone)
inline bool TzxWriter::IsPulserLeader(const Pulser &p_pulser)
{
    const TonePulser *pulser_ptr = dynamic_cast<const TonePulser *>( &p_pulser );
    if(pulser_ptr)
    {
        const auto &pattern = pulser_ptr->GetPattern();
        return pulser_ptr->GetMaxPulses() > pattern.size() &&       // more than a single
               ( pattern.size() == 1 || ( pattern.size() == 2 && pattern[0] == pattern[1] ));
    }
    return false;
}



// Is given Pulser a sync?
inline bool TzxWriter::IsPulserSync(const Pulser &p_pulser)
{
    const TonePulser *pulser_ptr = dynamic_cast<const TonePulser *>( &p_pulser );
    if(pulser_ptr)
    {
        const auto &pattern = pulser_ptr->GetPattern();
        return pattern.size() == pulser_ptr->GetMaxPulses();      // just one repeat of single pattern
    }
    return false;
}



// Is given Pulser spectrum data at normal/standard ROM speed?
// Can write as ID 10 - Standard Speed Data Block
inline bool TzxWriter::IsPulserSpectrumData(const Pulser &p_pulser)
{
    const DataPulser *pulser_ptr = dynamic_cast<const DataPulser *>( &p_pulser );
    if(pulser_ptr)
    {
        const auto &one_pattern  = pulser_ptr->GetOnePattern();
        const auto &zero_pattern = pulser_ptr->GetZeroPattern();
        return one_pattern.size() == 2 && one_pattern[0] == spectrum::tstate_one && one_pattern[1] == spectrum::tstate_one &&
               zero_pattern.size() == 2 && zero_pattern[0] == spectrum::tstate_zero && zero_pattern[1] == spectrum::tstate_zero;

    }
    return false;
}



// Is given Pulser a 'normal' turbo data block? With 2 same edges for each zero/one.
// (Can write as ID 11 - Turbo Speed Data Block)
inline bool TzxWriter::IsPulserTurboData(const Pulser &p_pulser)
{
    const DataPulser *pulser_ptr = dynamic_cast<const DataPulser *>( &p_pulser );
    if(pulser_ptr ) // && !IsPulserSpectrumData(p_pulser))
    {
        const auto &one_pattern  = pulser_ptr->GetOnePattern();
        const auto &zero_pattern = pulser_ptr->GetZeroPattern();
        return one_pattern.size() == 2 && one_pattern[0] == one_pattern[1] &&
               zero_pattern.size() == 2 && zero_pattern[0] == zero_pattern[1];

    }
    return false;
}





// Is given Pulser a zqloader turbo data block? One edge per bit.
// (Needs ID 19 - Generalized Data Block)
inline bool TzxWriter::IsZqLoaderTurboData(const Pulser &p_pulser)
{
    const DataPulser *pulser_ptr = dynamic_cast<const DataPulser *>( &p_pulser );
    return pulser_ptr && !IsPulserSpectrumData(*pulser_ptr) && !IsPulserTurboData(*pulser_ptr);
}



void TzxWriter::WriteBegin(std::ostream& p_stream)
{
    std::cout << "Start writing TZX file (ZXTape!)" << std::endl;
    p_stream << "ZXTape!";
    WriteBinary(p_stream, std::byte { 0x1A });
    WriteBinary(p_stream, std::byte { 1 });
    WriteBinary(p_stream, std::byte { 20 });
}





/// Write given Pulsers.
/// Alternate algorithm witten by Fredrick Meunier - Write as one single GeneralizedDataBlock.
/// Note:
/// Invalid p_tstate_dur can not happen and parameter is not even used by this function. Check Removed.
/// Tone/IsInfinite can not happen. Used only when 'tune' button was pressed (kept check)
/// There are also never tone pulsers with zero length. Datapulser also can not have zero length anymore (kept check)
/// Checks if writing succeeded moved to ZQLoader class (also for WAV writing)
/// So removed some tests for now. Most of these can never happen. If they do, sending audio, and
/// creating wav would also fail. To avoid same checks at multiple locations
/// better move checks a level 'up' eg at ZqLoader class. This was now done at least for tstate duration + Datapulser not empty.
void TzxWriter::WritePulsers(const Pulsers& p_pulsers, std::ostream& p_stream, uint32_t p_sample_rate)
{
    if (p_sample_rate)
    {
        std::stringstream ss;
        ss << "Tzx - Explicit WAV - equivalence mode with sample rate: " << p_sample_rate;
        std::cout << "Writing " + ss.str() << '\n';
        WriteInfo(p_stream, ss.str() );
    }
    else
    {
        std::stringstream ss;
        ss << "Tzx - Single GeneralizedDataBlock mode.";
        std::cout << "Writing " + ss.str() << '\n';
        WriteInfo(p_stream, ss.str());
    }
    // Pulsers describe a wait followed by an edge. TZX symbols describe the
    // level DURING a wait. Preserve that distinction across bytes and pauses.
    using Run = std::pair<WORD, bool>;
    std::vector<Run> runs;
    bool   level = false;
    double remainder = 0;
    bool   first = true;
    auto   append = [&](double ticks)
    {
        ticks += remainder;
        auto count = uint64_t(std::floor(ticks));
        remainder = ticks - double(count);
        while (count)
        {
            if (!runs.empty() && runs.back().second == level && runs.back().first < 65535)
            {
                auto n = std::min<uint64_t>(count, 65535 - runs.back().first);
                runs.back().first += WORD(n);
                count -= n;
            }
            else
            {
                auto n = std::min<uint64_t>(count, 65535);
                runs.emplace_back(WORD(n), level);
                count -= n;
            }
        }
    };
    for (const auto& pulser : p_pulsers)
    {
        if(pulser->GetDurationInTStates() == 0)
        {
            continue;       // empty data pulser or otherwise empty
        }
        auto tp = dynamic_cast<TonePulser *>(pulser.get());
        if(tp && tp->IsInfinite())
        {
            throw std::runtime_error("Cannot handle infinite tone when writing TZX file");
        }
        do
        {
            auto wait = pulser->GetDurationWait();
            if (p_sample_rate)
            {
                // Explicit WAV-equivalence mode: mirror SampleToWav's strict
                // comparison and per-edge time reset, not cumulative rounding.
                auto period = 1s / double(p_sample_rate);
                Doublesec elapsed{};
                uint64_t  samples = 0;
                do
                {
                    elapsed += period;
                    ++samples;
                } while (elapsed <= wait);
                if (first)
                {
                    --samples;
                }
                append(double(samples) / double(p_sample_rate) / spectrum::tstate_dur.count());
            }
            else
            {
                append(std::round(wait / spectrum::tstate_dur));
            }
            first = false;
            switch (pulser->GetEdge())
            {
            case Edge::toggle:
                level = !level;
                break;
            case Edge::zero:
                level = false;
                break;
            case Edge::one:
                level = true;
                break;
            default:
                break;
            }
        } while (!pulser->Next());
    }
    if (first) // No pulse events: only the TZX header and comment.
    {
        return;
    }
    // Close the final edge. WAV writes its final sample plus twenty tail samples.
    append(p_sample_rate ? 21.0 / p_sample_rate / spectrum::tstate_dur.count() : 1.0);

    // Pack explicit held levels into data symbols. Every block has real data;
    // unused alphabet entries are never referenced and have valid pulse lengths.
    for (size_t begin = 0; begin < runs.size();)
    {
        std::vector<Run>  alphabet;
        std::vector<BYTE> data;
        auto end = begin;
        for (; end < runs.size() && data.size() < 65536; ++end)
        {
            auto found = std::find(alphabet.begin(), alphabet.end(), runs[end]);
            if (found == alphabet.end())
            {
                if (alphabet.size() == 256)
                {
                    break;
                }
                alphabet.push_back(runs[end]);
                data.push_back(BYTE(alphabet.size() - 1));
            }
            else
            {
                data.push_back(BYTE(found - alphabet.begin()));
            }
        }
        GeneralizedDataBlock block{};
        block.totd = DWORD(data.size());
        block.npd = 1;
        block.asd = 0; // 256 symbols, eight bits per symbol.
        block.block_length = DWORD(block.GetBlockLength(data.size()));
        WriteBinary(p_stream, TzxBlockType::GeneralizedDataBlock);
        WriteBinary(p_stream, block);
        for (size_t i = 0; i < 256; ++i)
        {
            auto run = i < alphabet.size() ? alphabet[i] : Run{ WORD(1), false };
            GeneralizedDataBlock::SymDef symbol{};
            symbol.m_edge = run.second ? Edge::one : Edge::zero;
            WriteBinary(p_stream, symbol);
            WriteBinary(p_stream, run.first);
        }
        for (auto index : data)
        {
            WriteBinary(p_stream, index);
        }
        begin = end;
    }
}



/// Write given Pulsers.
/// Classic / compact algorithm.
void TzxWriter::WritePulsers(const Pulsers& p_pulsers, std::ostream& p_stream,  Doublesec p_tstate_dur)
{
    const Pulser *prevprev{};
    const Pulser *prev{};
    const Pulser *current{};
    int zqblocks = 0;       // logging only
    for(const auto &p : p_pulsers)
    {
        current = p.get();

        // Is it leader-sync-data? A standard Spectrum block?
        if(prevprev && IsPulserLeader(*prevprev) &&
           prev && IsPulserSync(*prev) &&
           IsPulserSpectrumData(*current))
        {
            WriteAsStandardSpectrum(p_stream, *dynamic_cast<const DataPulser *>( current ));
            prev    = nullptr;
            current = nullptr;
        }
        // Is it leader-sync-data? A 'standard' turbo block?
        else if(prevprev && IsPulserLeader(*prevprev) &&
                prev && IsPulserSync(*prev) &&
                IsPulserTurboData(*current))
        {
            WriteAsTurboData(p_stream, *dynamic_cast<const TonePulser *>( prevprev ), *dynamic_cast<const TonePulser *>( prev ), *dynamic_cast<const DataPulser *>( current ));
            prev    = nullptr;
            current = nullptr;
        }
        else if( /*prevprev && IsPulserLeader(*prevprev) && */
            prev && IsPulserSync(*prev) &&
            IsZqLoaderTurboData(*current))
        {
            // A zqloader turboblock, when leader is is the header, else the data.
            if (prevprev && IsPulserLeader(*prevprev))
            {
                zqblocks++;
                std::cout << "Block # " << zqblocks << " (ZQLoader header) ";
            }
            else
            {
                std::cout << "Block # " << zqblocks << " (ZQLoader data) ";
            }
            WriteAsZqLoaderTurboData(p_stream, dynamic_cast<const TonePulser*>(prevprev), *dynamic_cast<const TonePulser*>(prev), *dynamic_cast<const DataPulser*>(current));

            prev    = nullptr;
            current = nullptr;
        }
        else if(prevprev)
        {
            WriteAsTzxBlock(*prevprev, p_stream, p_tstate_dur);
        }

        prevprev = prev;
        prev     = current;
    }
    // Write remaining last two blocks when not already done so.
    if(prevprev)
    {
        WriteAsTzxBlock(*prevprev, p_stream, p_tstate_dur);
    }
    if(prev)
    {
        WriteAsTzxBlock(*prev, p_stream, p_tstate_dur);
    }
}


/// Write text description.
/// "This is meant to identify parts of the tape..."
/// Keep short. Max 255 chars long.
void TzxWriter::WriteInfo(std::ostream& p_stream, const std::string &p_text)
{
    WriteBinary(p_stream, TzxBlockType::Textdescription);
    WriteBinary(p_stream, BYTE(p_text.length()));
    for(auto c: p_text)
    {
        WriteBinary(p_stream, c);
    }
}


/// Write Custominfoblock.
/// "This block can be used to save any information you want..."
/// With id is 'ZQLoader'
void TzxWriter::WriteCustomInfo(std::ostream& p_stream, const std::string& p_text)
{
    WriteBinary(p_stream, TzxBlockType::Custominfoblock);
    std::string_view id = "ZQLoader";
    for (int n = 0; n < 0x10; n++)
    {
        WriteBinary(p_stream, (n < id.length()) ? id[n] : ' ');
    }
    WriteBinary(p_stream, DWORD(p_text.length()));
    for (auto c : p_text)
    {
        WriteBinary(p_stream, c);
    }
}


// Write any Pulser as TzxBlock
void TzxWriter::WriteAsTzxBlock(const Pulser &p_pulser, std::ostream &p_stream,  Doublesec p_tstate_dur)
{
    if(dynamic_cast<const TonePulser *>( &p_pulser ))
    {
        WriteAsTzxBlock(*dynamic_cast<const TonePulser *>( &p_pulser ), p_stream, p_tstate_dur);
    }
    if(dynamic_cast<const PausePulser *>( &p_pulser ))
    {
        WriteAsTzxBlock(*dynamic_cast<const PausePulser *>( &p_pulser ), p_stream, p_tstate_dur);
    }
    if(dynamic_cast<const DataPulser *>( &p_pulser ))
    {
        WriteAsTzxBlock(*dynamic_cast<const DataPulser *>( &p_pulser ), p_stream, p_tstate_dur);
    }
}



// Write a tone (eg leader).
// Puretone or GeneralizedDataBlock
void TzxWriter::WriteAsTzxBlock(const TonePulser &p_pulser, std::ostream &p_stream, Doublesec p_tstate_dur)
{
    const auto &pattern = p_pulser.GetPattern();
    auto max_pulses     = p_pulser.GetMaxPulses();
    if(pattern.size() == 1)
    {
        std::cout << "Tone: Puretone patt=" << pattern[0] << " #pulses=" << max_pulses << " Dur=" << (( max_pulses * pattern[0] ) * p_tstate_dur ).count() << "sec" << std::endl;
        WriteBinary(p_stream, TzxBlockType::Puretone);
        WriteBinary(p_stream, WORD(pattern[0]));
        WriteBinary(p_stream, WORD(max_pulses));
        DebugLog(" [End Tone: Puretone]\n");
    }
    else if(pattern.size() == 2 && pattern[0] == pattern[1])
    {
        std::cout << "Tone: Puretone patt=" << pattern[0] << " #pulses=" << 2 * max_pulses << " Dur=" << (( 2 * max_pulses * pattern[0] ) * p_tstate_dur ).count() << "sec" << std::endl;
        WriteBinary(p_stream, TzxBlockType::Puretone);
        WriteBinary(p_stream, WORD(pattern[0]));
        WriteBinary(p_stream, WORD(2 * max_pulses));
        DebugLog(" [End Tone: Puretone]\n");
    }
    else
    {
        // need to write as GeneralizedDataBlock (instead of Puretone) because pulses have different length
        WriteBinary(p_stream, TzxBlockType::GeneralizedDataBlock);
        GeneralizedDataBlock generalized_data_block{};
        generalized_data_block.pause        = 0;
        generalized_data_block.totp         = 1;        // one tone
        generalized_data_block.npp          = BYTE(pattern.size());
        generalized_data_block.asp          = 2;        // one symbol but keep power of 2

        generalized_data_block.totd         = 0;        // no data
        generalized_data_block.npd          = 0;        // should not be used when totd is 0
        generalized_data_block.asd          = 2;        // should not be used when totd is 0 But '0 = 256'. Must be power of 2.
        generalized_data_block.block_length = DWORD(generalized_data_block.GetBlockLength(0));
        std::cout << "Tone: GeneralizedDataBlock pattern-size=" << pattern.size() << " #pulses=" << max_pulses << " block_length=" << generalized_data_block.block_length << std::endl;
#ifdef DEBUG_TZX
        auto pos_start = p_stream.tellp();
#endif
        WriteBinary(p_stream, generalized_data_block);
        DebugLog(" | SymDef: ");
        // Symbol definitions
        if( generalized_data_block.totp > 0)                          // Note: is 1! This defines the one and only tone.
        {
            for(int asp = 0; asp < generalized_data_block.asp; asp++) // Note: there is one only!
            {
                GeneralizedDataBlock::SymDef symdef{};
                symdef.m_edge = Edge::toggle;
                WriteBinary(p_stream, symdef);
                for (int npp = 0; npp < generalized_data_block.npp; npp++)
                {
                    WriteBinary(p_stream, WORD(pattern[npp]));
                }
            }
            DebugLog(" | Prle: ");
            // Symbol sequence (which symbol + count)
            for (unsigned totp = 0u; totp < generalized_data_block.totp; totp++)     // Note: there is one only!
            {
                GeneralizedDataBlock::Prle prle{};
                prle.m_symbol      = BYTE(totp); // the one and only symbol
                prle.m_repetitions = WORD(max_pulses / generalized_data_block.npp);
                WriteBinary(p_stream, prle);
            }
        }

        if(generalized_data_block.totd > 0)     // Note: is 0. (no data)
        {
            // no data so no SYMDEF[ASD]/PRLE[TOTD]
        }
#ifdef DEBUG_TZX
        auto pos_end = p_stream.tellp();
        CheckGeneralizedDatablock(0, pos_start, pos_end, generalized_data_block);
#endif
        DebugLog(" [End Tone: GeneralizedDataBlock]\n");
    }
}



// Write a pause.
// Long pauses are written as PauseOrStopthetapecommand
// Short ones as (empty) GeneralizedDataBlock, can also have edge at end.
void TzxWriter::WriteAsTzxBlock(const PausePulser &p_pulser, std::ostream& p_stream, Doublesec p_tstate_dur)
{
    auto edge                = p_pulser.GetEdgeAfterWait();
    auto duration_in_tstates = p_pulser.GetDurationInTStates();
    auto len_in_ms           = WORD(( 1000.0 * duration_in_tstates * p_tstate_dur ).count());
    if(duration_in_tstates > 35000 /* 0xffff */ && edge == Edge::no_change) // 10ms
    {
        std::cout << "Pause: PauseOrStopthetapecommand " << len_in_ms << "ms; (TStates=" << duration_in_tstates << ")" << std::endl;
        WriteBinary(p_stream, TzxBlockType::PauseOrStopthetapecommand);
        WriteBinary(p_stream, len_in_ms);
        DebugLog(" [End Pause]\n");
    }
    else
    {
        // need to write as GeneralizedDataBlock because PauseOrStopthetapecommand is not accurate
        // enough and might need edge at end of pause
        WriteBinary(p_stream, TzxBlockType::GeneralizedDataBlock);
        GeneralizedDataBlock generalized_data_block{};
        generalized_data_block.pause        = 0;
        generalized_data_block.totp         = 2;    // pause, then the edge
        generalized_data_block.npp          = 1;    // max pulses at SymDef
        generalized_data_block.asp          = 2;    // two symbols one for pause one for edge

        generalized_data_block.totd         = 0;    // no data
        generalized_data_block.npd          = 0;    // should not be used when totd is 0
        generalized_data_block.asd          = 2;    // should not be used when totd is 0 But '0 = 256'. Must be power of 2.
        generalized_data_block.block_length = DWORD(generalized_data_block.GetBlockLength(0));
        std::cout << "Pause: GeneralizedDataBlock " << len_in_ms << "ms; (TStates=" << duration_in_tstates << ") Egde= " << edge << std::endl;
#ifdef DEBUG_TZX
        auto pos_start = p_stream.tellp();
#endif
        WriteBinary(p_stream, generalized_data_block);

        if( generalized_data_block.totp > 0)        // Note: is 2! This defines the two symbols
        {
            DebugLog(" | Symdef#1: ");
            // first symdef for pause (need to wait first) (this is the actual pause)
            GeneralizedDataBlock::SymDef symdef{};
            symdef.m_edge = Edge::no_change;
            WriteBinary(p_stream, symdef);
            WriteBinary(p_stream, WORD(duration_in_tstates));

            DebugLog(" | Symdef#2: ");
            // 2nd symdef for just an edge
            symdef.m_edge = edge;
            WriteBinary(p_stream, symdef);
            WriteBinary(p_stream, WORD(0));     // TODO! 1? else maybe ignored! no waits here


            // write pause (1x) - sync(1x) sequence.
            for (unsigned totp = 0; totp < generalized_data_block.totp; totp++)     // is 2
            {
                DebugLog(( " | Prle#" + std::to_string(totp) + ": " ));
                GeneralizedDataBlock::Prle prle {};
                prle.m_symbol      = BYTE(totp);
                prle.m_repetitions = 1;
                WriteBinary(p_stream, prle);
            }
        }

        if(generalized_data_block.totd > 0)     // Note: is 0. (no data)
        {
            // no data so no SYMDEF[ASD]/PRLE[TOTD]
        }
#ifdef DEBUG_TZX
        auto pos_end = p_stream.tellp();
        CheckGeneralizedDatablock(0, pos_start, pos_end, generalized_data_block);
#endif
        DebugLog(" [End Pause: GeneralizedDataBlock]\n");
    }

}



// Write a generalizedDataBlock with *just* data.
// No pilot/sync.
// Not (yet) used (anymore).
void TzxWriter::WriteAsTzxBlock(const DataPulser &p_pulser, std::ostream& p_stream, Doublesec p_tstate_dur)
{
    (void)p_tstate_dur;
    const auto &one_pattern  = p_pulser.GetOnePattern();
    const auto &zero_pattern = p_pulser.GetZeroPattern();
    const auto  data_size    = p_pulser.GetTotalSize();     // # bytes

    WriteBinary(p_stream, TzxBlockType::GeneralizedDataBlock);

    GeneralizedDataBlock generalized_data_block{};
    generalized_data_block.pause = 0;

    generalized_data_block.totp  = 0;    // no pilot/sync block here (just data)
    generalized_data_block.npp   = 0;    // not used when totp is 0
    generalized_data_block.asp   = 2;    // not used when totp is 0, but 0 is 256. Also keep power of 2

    generalized_data_block.totd  = DWORD(data_size * 8);                                   // so # bits
    generalized_data_block.npd   = BYTE(std::max(zero_pattern.size(), one_pattern.size())); // eg 2 for standard, 1 for turbo
    generalized_data_block.asd   = 2;                                                       // we have a pattern for 0 and for 1

    generalized_data_block.block_length = DWORD(generalized_data_block.GetBlockLength(data_size));
    std::cout << "Data only: GeneralizedDataBlock: #bytes: " << data_size << "  " << generalized_data_block << std::endl;
#ifdef DEBUG_TZX
    auto pos_start = p_stream.tellp();
#endif
    WriteBinary(p_stream, generalized_data_block);

    if(generalized_data_block.totp > 0)      // Note: is 0. (no leader/sync))
    {
        // no pulses, so no SYMDEF[ASP]/PRLE[TOTP]
    }

    for(int asd = 0; asd < generalized_data_block.asd; asd++)     // should be 2. Pattern for 0 and 1
    {
        DebugLog( "\n| SymDef#" + std::to_string(asd) + ": ");
        GeneralizedDataBlock::SymDef symdef{};
        symdef.m_edge = Edge::toggle;      // toggle
        WriteBinary(p_stream, symdef);
        const auto & pattern = ( asd == 0 ) ? zero_pattern : one_pattern;
        for (int npd = 0; npd < generalized_data_block.npd; npd++)        // should be 1 for turbo blocks; 2 for standard speed.
        {
            WriteBinary(p_stream, ( npd < pattern.size()) ? WORD(pattern[npd]) : WORD(0));
        }
    }

    DebugLog(" | Data: ");
    // The actual data follows here
    for(int i = 0; i < data_size; i++)
    {
        WriteBinary(p_stream, p_pulser.GetByte(i));
    }
#ifdef DEBUG_TZX
    auto pos_end = p_stream.tellp();
    CheckGeneralizedDatablock(data_size, pos_start, pos_end, generalized_data_block);
#endif
    DebugLog(" [End Data: GeneralizedDataBlock]\n");

}



// Write as ID 0x10 - StandardSpeedDataBlock.
// Has predefined pilot and sync.
void TzxWriter::WriteAsStandardSpectrum(std::ostream& p_stream, const DataPulser &p_data)
{
    auto len = p_data.GetTotalSize();
    std::cout << "StandardSpeedDataBlock, data length = " << len << std::endl;
    WriteBinary(p_stream, TzxBlockType::StandardSpeedDataBlock);
    WriteBinary(p_stream, WORD(1000));     // pause after this block
    WriteBinary(p_stream, WORD(len));

    for(int i = 0; i < len; i++)
    {
        WriteBinary(p_stream, p_data.GetByte(i));
    }
}



// Write as ID 0x11 - Turbo Speed Data Block
void TzxWriter::WriteAsTurboData(std::ostream& p_stream, const TonePulser &p_pilot, const TonePulser &p_sync, const DataPulser &p_data)
{
    auto len = p_data.GetTotalSize();
    WriteBinary(p_stream, TzxBlockType::TurboSpeedDataBlock);
    TurboSpeedDataBlock block{};
    block.length_of_pilot_pulse       = WORD(p_pilot.GetPattern()[0]);
    block.length_of_sync_first_pulse  = WORD(p_sync.GetPattern()[0]);
    block.length_of_sync_second_pulse = WORD(p_sync.GetPattern()[1]);
    block.length_of_zero_bit_pulse    = WORD(p_data.GetZeroPattern()[0]);
    block.length_of_one_bit_pulse     = WORD(p_data.GetOnePattern()[0]);
    block.length_of_pilot_tone        = WORD(p_pilot.GetMaxPulses());
    block.used_bits_last_byte         = 8;
    block.pause                       = 0;
    block.length[0]                   = len & 0xff; // bit of weird 24 bit length
    block.length[1]                   = BYTE(( len & 0xff00 ) >> 8);
    block.length[2]                   = BYTE(( len & 0xff0000 ) >> 16);
    std::cout << "TurboSpeedDataBlock: Pilot length = " << ( 1000.0 * block.length_of_pilot_tone * block.length_of_pilot_pulse * spectrum::tstate_dur.count()) << "  " << block << std::endl;
    WriteBinary(p_stream, block);
    for(int i = 0; i < len; i++)
    {
        WriteBinary(p_stream, p_data.GetByte(i));
    }
    DebugLog("End TurboSpeedDataBlock\n");
}



// Write as ID 0x19 - GeneralizedDataBlock
// A ZQ Loader turbo block has:
// *optionally* a pilot tone (before header only)
// a sync; (can also be minisync)
// then data with one edge per bit.
// p_leader can be nullptr when there is no pilot tone.
// *1) remove edge at (start of) first bit (01: "same as the current level (no edge - prolongs the previous pulse)")
// *2) add an egde before the eobd at the last bit
// *3) To compensate for 1 add an egde at end of msync (by adding 1 extra t state)  ->  npp +=1
// *4) Only write edge at end of minisync after a leader+ls (so when writing header block)
void TzxWriter::WriteAsZqLoaderTurboData(std::ostream &p_stream, const TonePulser *p_leader_tone, const TonePulser &p_sync, const DataPulser &p_data)
{
    const auto &one_pattern  = p_data.GetOnePattern();
    const auto &zero_pattern = p_data.GetZeroPattern();
    const auto  data_size    = p_data.GetTotalSize(); // # bytes
    auto delay_after_byte    = p_data.GetExtraDelayAfterByte();

    const TonePulser *leader_tone = p_leader_tone ? IsPulserLeader(*p_leader_tone) ? p_leader_tone : nullptr : nullptr;

    WriteBinary(p_stream, TzxBlockType::GeneralizedDataBlock);

    GeneralizedDataBlock generalized_data_block{};
    generalized_data_block.pause = 0;

    generalized_data_block.totp  = leader_tone ? 2 : 1;               // a pilot + sync OR just a sync (then its the minisync)
    generalized_data_block.asp = 2;// leader_tone ? 2 : 1;            // #symbol defs. a symbol for pilot + sync OR just a sync (then its the minisync)
                                                                      // For rtzx needs to be a power of 2.

    if(!delay_after_byte)
    {
        generalized_data_block.npp  = BYTE(std::max(leader_tone ? leader_tone->GetPattern().size() : 0, p_sync.GetPattern().size()));
        generalized_data_block.npd  = BYTE(std::max(zero_pattern.size(), one_pattern.size())); // should be 1 for zqloader turbo blocks
        generalized_data_block.asd  = 2;               // we have a pattern for 0 and for 1
        generalized_data_block.totd = DWORD(data_size * 8);  // so # bits
    }
    else
    {
        generalized_data_block.npp  = BYTE(std::max(leader_tone ? leader_tone->GetPattern().size() : 0, 1 + p_sync.GetPattern().size()));    // add  1 + for *3)
        generalized_data_block.npd  = 1 + BYTE(std::max(8 * zero_pattern.size(), 8 * one_pattern.size())); // should be 8 -> 9 add 1 + for *2)
        generalized_data_block.asd  = 0;               // 0=256! we have a pattern for 256 byte values
        generalized_data_block.totd = DWORD(data_size);      // so # bytes
    }
    generalized_data_block.block_length = DWORD(generalized_data_block.GetBlockLength(data_size));
    std::cout << "GeneralizedDataBlock: #bytes: " << data_size << "  " << generalized_data_block << std::endl;
#ifdef DEBUG_TZX
    auto pos_start = p_stream.tellp();
#endif
    WriteBinary(p_stream, generalized_data_block);

    // totp = 2 (leadertone + sync) or 1 (just sync) 
    // where sync=leader-sync + minisync or just minisync
    if(generalized_data_block.totp > 0)                           // "This field is present only if TOTP>0"
    {
        // Write pulse-symbol definitions, should be 2 (leader-tone + syncs) or 1 (minisync) but best have it to be power of 2.
        // Rest is padded with 0.
        for(int asp = 0; asp < generalized_data_block.asp; asp++)
        {
            DebugLog("\n| Symdef: ");
            GeneralizedDataBlock::SymDef symdef{};
            if(leader_tone)
            {
                // egde when a leader tone is present (so is ZQLoader header data block)
                symdef.m_edge = Edge::toggle;   // <- edge for leader-sync
            }
            else
            {
                // *4) no leader so no leader-sync. (so is ZQLoader main data block)
                symdef.m_edge = Edge::no_change;
            }
            WriteBinary(p_stream, symdef);
            // Write pulse_lengths for symdef
            for(int npp = 0; npp < generalized_data_block.npp; npp++)      
            {
                bool is_leader_tone = ( asp == 0 && leader_tone);        // when there is a leader then the first symbol is the leader tone.
                const auto &pattern = is_leader_tone ? leader_tone->GetPattern() : p_sync.GetPattern();
                if(!is_leader_tone && delay_after_byte)
                {
                    // write the pattern for the sync (+ minisync)
                    WriteBinary(p_stream, ( npp < pattern.size()) ? WORD(pattern[npp]) :
                                          ( npp == pattern.size()) ? WORD(1)  : // Should be 1 <- this is *3) extra egde at end of msync
                                            WORD(0));                           // ^fuse/tap2wav does not handle this correctly!
                }
                else
                {
                    // write the pattern for the leader tone or sync + minisync
                    WriteBinary(p_stream, ( npp < pattern.size()) ? WORD(pattern[npp]) : WORD(0));
                }
            }
        }
        // Write pulse-sequece
        for (unsigned totp = 0; totp < generalized_data_block.totp; totp++)     // 2 (leader+sync) or 1 (sync)
        {
            DebugLog("\n| Prle: ");
            GeneralizedDataBlock::Prle prle {};
            prle.m_symbol      = BYTE(totp);
            bool is_leader_tone = ( totp == 0 && leader_tone);
            prle.m_repetitions = WORD(is_leader_tone ?
                                      leader_tone->GetMaxPulses() / leader_tone->GetPattern().size()
                                        : 1);
            WriteBinary(p_stream, prle);
        }
    }
    // "0=256"
    auto maxasd = generalized_data_block.asd == 0 ? 256 : generalized_data_block.asd;
    for(int asd = 0; asd < maxasd; asd++)  // should be 2: a pattern for '0' and '1' / or 256 when delay_after_byte
    {
        DebugLog("\n| SymDef#" + std::to_string(asd) + ": ");
        GeneralizedDataBlock::SymDef symdef{};
        if(!delay_after_byte)
        {
            symdef.m_edge = Edge::toggle;      // toggle
            WriteBinary(p_stream, symdef);
            const auto & pattern = ( asd == 0 ) ? zero_pattern : one_pattern;
            for (int npd = 0; npd < generalized_data_block.npd; npd++)        // should be 1 for our turbo blocks
            {
                WriteBinary(p_stream, ( npd < pattern.size()) ? WORD(pattern[npd]) : WORD(0));
            }
        }
        else
        {
            symdef.m_edge = Edge::no_change;      // *1) remove edge at (start of) first bit
            WriteBinary(p_stream, symdef);
            for (int npd = 0; npd < 8; npd++)
            {
                bool bit = ( asd >> ( 7 - npd )) & 0x1;
                WriteBinary(p_stream, bit ? WORD(one_pattern[0]) : WORD(zero_pattern[0]));
            }
            WriteBinary(p_stream, WORD(delay_after_byte));       // *2) add an egde before the eobd at the last bit + eobd itself
        }
    }
    DebugLog("\n| Data: ");
    for(int i = 0; i < data_size; i++)
    {
        WriteBinary(p_stream, p_data.GetByte(i), false);
    }
#ifdef DEBUG_TZX
    auto pos_end = p_stream.tellp();
    CheckGeneralizedDatablock(data_size, pos_start, pos_end, generalized_data_block);
#endif
    DebugLog(" [End Data: GeneralizedDataBlock]\n");
}
