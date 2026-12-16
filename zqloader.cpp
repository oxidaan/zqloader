// ==============================================================================
// PROJECT:         zqloader
// FILE:            zqloader.cpp
// DESCRIPTION:     Implementation of class ZQLoader.
//                  This is the main ZQLoader interface used for both commandline
//                  as qt ui tool.
//
// Copyright (c) 2024 Daan Scherft [Oxidaan]
// This project uses the MIT license. See LICENSE.txt for details.
// ==============================================================================
// uses pimpl

#include "pulsers.h"        // FM: supply the Pulser type when compiling with macOS libc++.
#include "zqloader.h"
#include "tools.h"
#include "spectrum_loader.h"
#include "taploader.h"
#include "tzxloader.h"
#include "turboblocks.h"
#include "memoryblock.h"
#include "spectrum_screen.h"
#include "taptoturboblocks.h"
#include "z80snapshot_loader.h"
#include "samplesender.h"
#include "sampletowav.h"
#include "loader_defaults.h"
#include "tzxwriter.h"
#include <iostream>
#include <fstream>
#include <filesystem>
#include "loaderparameters.h"
namespace fs = std::filesystem;



// ** version **
LIB_API const char *GetVersion()
{
    return "3.1.1 RC1";
}



class ZQLoader::Impl
{
public:

    Impl(const Impl&) = delete;
    Impl(Impl&&) noexcept = default;
    Impl& operator =(Impl&&) = default;
    Impl& operator =(const Impl&) = delete;
    Impl() = default;


    /// Set normal filename (eg the top filename in the dialog)
    /// p_zxfilename is first filename to load as in LOAD "filename"
    void SetNormalFilename(fs::path p_filename, const std::string& p_zxfilename)
    {
        m_normal_filename = std::move(p_filename);
        if (!FileIsZqLoader(m_normal_filename))
        {
            AddNormalSpeedFile(m_normal_filename, p_zxfilename);    // when p_filename emtpy makes it zqloader.tap
        }
    }



    /// Set and adds turbo filename eg the 2nd filename in the dialog.
    /// This adds all data as turbo blocks and then pulsers to m_spectrumloader.
    /// p_zxfilename is first filename to load as in LOAD "filename"
    void SetTurboFilename(fs::path p_filename, const std::string& p_zxfilename)
    {
        if (!p_filename.empty() && p_filename.string()[0] != '[')
        {
            m_turbo_filename = std::move(p_filename);
            AddTurboSpeedFile(m_turbo_filename, p_zxfilename);
        }
    }

    void LoadFiles(const std::string& p_zxfilename)
    { 
        if (!FileIsZqLoader(m_normal_filename))
        {
            AddNormalSpeedFile(m_normal_filename, p_zxfilename);    // when p_filename emtpy makes it zqloader.tap
        }
        AddTurboSpeedFile(m_turbo_filename, p_zxfilename);
    }


    /// Set output file to write (tzx or tap)
    /// Also set action  - when empty play audio.
    void SetOutputFilename(fs::path p_outputfilename, bool p_allow_overwrite)
    {
        if (ToLower(p_outputfilename.extension().string()) == ".tzx")
        {
            m_action = Action::write_tzx;
        }
        else if (ToLower(p_outputfilename.extension().string()) == ".wav")
        {
            m_action = Action::write_wav;
        }
        else if (!p_outputfilename.empty()  && p_outputfilename.string()[0] != '[')
        {
            throw std::runtime_error("Invalid output filename extension (must be .tzx or .wav)");
        }
        else
        {
            m_action = Action::play_audio;
        }
        m_allow_overwrite = p_allow_overwrite;
        m_output_filename = std::move(p_outputfilename);
    }



    /// Set volume left + right (-100, 100)
    void SetVolume(int p_volume_left, int p_volume_right)
    {
        m_volume_left = p_volume_left;
        m_volume_right = p_volume_right;
        m_sample_sender.SetVolume(m_volume_left, m_volume_right);
    }




    /// Set spectrum clock frequency -> m_spectrumloader
    void SetSpectrumClock(int p_spectrum_clock)
    {
        // some reasonable range
        // dont accept 35000000 either probably typo
        if (p_spectrum_clock < (spectrum::spectrum_clock / 2) ||
           p_spectrum_clock >= (spectrum::spectrum_clock * 10))
        {
            throw std::runtime_error("Invalid value (" + std::to_string(p_spectrum_clock) + ") for ZX Spectrum clock Frequeny");
        }
        m_loader_parameters.spectrum_clock = p_spectrum_clock;
        m_spectrumloader.SetTstateDuration(1s / double(p_spectrum_clock));
    }



    /// Get estimated duration
    /// Not 100% accurate because discrepancy between miniaudio sample rate and time we actually need.
    /// See remark at  SampleSender::GetNextSample
    std::chrono::milliseconds GetEstimatedDuration() const
    {
        return GetLoaderParameters().catch_up ?
            std::chrono::duration_cast<std::chrono::milliseconds>(m_spectrumloader.GetDurationInSeconds()) :
            std::chrono::duration_cast<std::chrono::milliseconds>(1.2 * m_spectrumloader.GetDurationInSeconds());
    }



    /// Play an infinite leader tone for tuning.
    void PlayleaderTone()
    {
        std::cout << 1 + &*R"(
<b>Playing an endless leader tone for sound tuning...</b>
- Connect the audio cable from the host computer to the ZX Spectrum <b>EAR</b> input.
- At the ZX Spectrum type <i>LOAD ""</i> (and press ENTER).
- Set <b>volume to max</b>, both in the operating system as well as the dials above.
- Make <b>sure no other sound</b> is playing.
- Sometimes a stereo cable is better, sometimes mono:
&nbsp;&nbsp;When the ZX-Spectrum and the host computer are sharing a common (electrical) ground, a stereo cable is probably best.
&nbsp;&nbsp;When using a stereo cable, it is best to invert one sound output (left or right); you can use the volume dials for that.
&nbsp;&nbsp;(Just turn one dial fully to the left)
&nbsp;&nbsp;In other cases, a mono cable may give better results.
&nbsp;&nbsp;(See also, for example <a href="https://retrocomputing.stackexchange.com/questions/773/loading-zx-spectrum-tape-audio-in-a-post-cassette-world">here...</a>.)
- On the ZX Spectrum next, use a stereo cable, connect it to EAR/MIC, and set one of the volume dials (left probably) to zero.
)";
#ifdef _WIN32
        std::cout << 1 + &*R"(
- At Windows make sure <b>Audio Enhancements</b> are switched off.
&nbsp;&nbsp;Eg at <i>Settings -> System -> Sound -> Speakers -> Advanced</i>
&nbsp;&nbsp;Switch off <i>Audio Enhancements</i> there.
        )";
#endif
        std::cout << "When all is good you get the familiar red/cyan stripes slowly moving up.\n" << std::endl;

        m_spectrumloader.AddEndlessLeader();
        m_spectrumloader.Attach(m_sample_sender);
        m_sample_sender.SetVolume(m_volume_left, m_volume_right).SetSampleRate(GetLoaderParameters().sample_rate).SetCatchUp(GetLoaderParameters().catch_up);
        m_sample_sender.Start();            // Play!
        m_is_busy = true;
    }

    static const LoaderParameters &GetLoaderParameters() 
    {
        return m_loader_parameters;
    }

    /// Run it (go pressed)
    void Run(bool p_threaded)
    {
        Check();
        std::cout << GetLoaderParameters().GetDebugString() << '\n';      // "Duration of Zero / One ... etc
        std::cout << "Estimated duration: " << GetEstimatedDuration().count() << "ms  (" << m_spectrumloader.GetDurationInTStates() << " TStates)" << std::endl;
        m_spectrumloader.SetOnDone([this]
        {
            OnDone();
        });
        m_start_time = std::chrono::steady_clock::now();      // to measure duration only
        if(m_action == Action::play_audio)
        {
            // normal, so play as sound
            m_spectrumloader.Attach(m_sample_sender);
            m_sample_sender.SetVolume(m_volume_left, m_volume_right).SetSampleRate(GetLoaderParameters().sample_rate).SetCatchUp(GetLoaderParameters().catch_up);
            if(p_threaded)
            {
                m_is_busy = true;
                m_sample_sender.Start();           // Play! Thread
            }
            else
            {
                m_is_busy = true;
                m_sample_sender.Run();            // Play! Wait for finish
                // Reset();
            }
        }
        else if (m_action == Action::write_wav)
        {
            // Write to wav file
            auto outputfilename     = GetOutputFilename();
            std::ofstream filewrite = OpenFileToWrite(outputfilename, m_allow_overwrite);
            SampleToWav   wav_writer;
            m_spectrumloader.Attach(wav_writer);
            wav_writer.SetVolume(m_volume_left, m_volume_right).SetSampleRate(GetLoaderParameters().sample_rate).SetCatchUp(GetLoaderParameters().catch_up);
            wav_writer.WriteToFile(filewrite);
            if(!filewrite)
            {
                throw std::runtime_error("Error writing file: " + outputfilename.string());
            }
            std::cout << "Written " << (outputfilename.is_absolute() ? outputfilename : std::filesystem::current_path() / outputfilename) << " with size: " << wav_writer.GetSize() << " and duration: " << wav_writer.GetDuration().count() << "s" << std::endl;
        }
        else if (m_action == Action::write_tzx)
        {
            // Write to tzx file
            auto outputfilename     = GetOutputFilename();
            std::ofstream filewrite = OpenFileToWrite(outputfilename, m_allow_overwrite);
            WriteTzxFile(filewrite, GetLoaderParameters().catch_up);        // mis-use m_catch_up as algortihm selection
            if(!filewrite)
            {
                throw std::runtime_error("Error writing file: " + outputfilename.string());
            }
            std::cout << "Written " << (outputfilename.is_absolute() ? outputfilename : std::filesystem::current_path() / outputfilename) << std::endl;
        }
    }



    /// Only used for fun attributes and video fun.
    void AddMemoryBlock(MemoryBlock p_block, uint16_t p_load_address)
    {
        m_turboblocks.AddMemoryBlockAsTurboBlock(std::move(p_block), p_load_address);
        m_turboblocks.MoveToLoader(m_spectrumloader, true);
    }



    /// Stop/cancel playing immidiately
    /// Keeps preloaded state
    /// Can cause tape loading error when not calling WaitUntilDone first.
    void Stop()
    {
        auto is_preloaded = m_is_preloaded; // keep
        Reset();
        m_is_preloaded = is_preloaded;
    }



    /// reset by move assigning empty/new instance.
    /// (Will stop sending immidiately).
    /// Can cause tape loading error when not calling WaitUntilDone first.
    void Reset()
    {
        auto onDone         = std::move(m_OnDone);        // keep call back
        auto exe_path       = std::move(m_exe_path);
        SampleSender remove = std::move(m_sample_sender); // <- Because else move assign causes problems. Dtor target not called. So ma_device_uninit not called.
        *this      = Impl();
        m_exe_path = std::move(exe_path);
        m_OnDone   = std::move(onDone);
    }



    /// Prepare for preloading.
    void SetPreload()
    {
        AddZqLoader(true, m_normal_filename);
        m_turboblocks.MoveToLoader(m_spectrumloader, true);     // needed else 'no files added nothing to do'
        m_is_preloaded = true;
    }



    std::chrono::milliseconds GetCurrentTime() const
    {
        auto now = std::chrono::steady_clock::now();
        return std::chrono::duration_cast<std::chrono::milliseconds>(now - m_start_time);
    }



    void Test()
    {
        extern uint16_t Test(TurboBlocks & p_blocks, const fs::path &p_filename);
        auto adr = Test(m_turboblocks, "");
        m_turboblocks.AddZqLoader(FindZqLoaderTapfile(false));
        m_turboblocks.Finalize(adr);
        m_turboblocks.MoveToLoader(m_spectrumloader);
        Run(true);
    }



    void SetLoaderCopyTarget(uint16_t p_address)
    {
        m_loader_parameters.loader_copy_start = p_address;
        if(p_address != 0)      // fixed address (not automatic)
        {
            m_turboblocks.SetLoaderCopyTarget(p_address);
        }
    }


private:

    // Write as tzx file to given stream
    // p_how: true use alternate algorithm witten by Fredrick Meunier
    // else use classic algorithm
    void WriteTzxFile(std::ostream& p_filewrite, bool p_how) const
    {
        std::cout << 1 + &*R"(
<b>Warning: ZQLoader needs TZX 'GeneralizedDatablock' and that is a disaster! There are no tools out there that
can reliably read them. Most simulators make a mess of it. Some accept it only at very low speed, other some simualors crash,
some only accept it when there is a obvious error in the tzx file - doesn't make sense. 
Also there are no tools than can play it back as sound. So writing a tzx file makes no
sense. It is basically just garbage. Sorry.
</b>)";


        extern const char* GetVersion();
        TzxWriter::WriteBegin(p_filewrite);
        TzxWriter::WriteInfo(p_filewrite, std::string("File written by ZQLoader version ") + GetVersion());
        TzxWriter::WriteInfo(p_filewrite, std::string("Converted from file: ") + m_turbo_filename.filename().string());
        std::stringstream ss;
        ss << GetLoaderParameters().GetDebugString();
        TzxWriter::WriteInfo(p_filewrite, ss.str());        // debug info
        TzxWriter::WriteCustomInfo(p_filewrite, GetLoaderParameters().ToString());  // loadable info
        if (p_how)
        {
            m_spectrumloader.WritePulsersAsTzx(p_filewrite, GetLoaderParameters().sample_rate);
        }
        else
        {
            m_spectrumloader.WritePulsersAsTzx(p_filewrite);
        }
    }



    // runs in miniaudio / samplesender thread
    // Called when done loading 
    void OnDone()
    {
        if(m_is_busy)
        {
            m_time_needed = GetCurrentTime();
            std::cout << "Took: " << std::dec << m_time_needed.count() << " ms\n" << std::endl;
            m_is_busy = false;
        }
        if(m_OnDone && m_action == Action::play_audio)
        {
            m_OnDone();
        }

    }



    // Try to find the path/to/zqloader.tap
    // (when p_filename has no path yet)
    // Throws when file not found.
    fs::path FindZqLoaderTapfile(bool p_128_mode, const fs::path &p_filename = "") const
    {
        fs::path filename = p_filename;
        if(filename.empty() || filename.string()[0] == '[')
        {
            filename = p_128_mode ? "zqloader128.tap" : "zqloader48.tap";
        }
        if(!FileIsZqLoader(filename))
        {
            throw std::runtime_error("First file needs to be a version of zqloader (now: '" + filename.string() + "')");
        }

        if(filename == filename.filename())     // given just zqloader.tap w/o path so try to find
        {
            // Try to find zqloader.tap file
            if (!std::filesystem::exists(filename))
            {
                // try at current executable directory by default
                filename = m_exe_path / filename.filename();
            }
            if (!std::filesystem::exists(filename))
            {
                // try at current executable directory/z80 by default
                filename = m_exe_path / "z80" / filename.filename();
            }
            if (!std::filesystem::exists(filename))
            {
                // then workdir
                filename = std::filesystem::current_path() / filename.filename();
            }
            if (!std::filesystem::exists(filename))
            {
                // then workdir/z80
                filename = std::filesystem::current_path() / "z80" / filename.filename();
            }
        }
        if (!std::filesystem::exists(filename))
        {
            throw std::runtime_error("ZQLoader file '" + filename.string() + "' not found. (checked: "
                                     + m_exe_path.string() + ", " + std::filesystem::current_path().string() +
                                     ") Please give path/to/zqloader.tap. (this is the tap file that contains the ZX Spectrum turboloader)");
        }
        return filename;
    }





    // Add given normal speed file (tap/tzx) to m_spectrumloader
    // Should not be zqloader.
    void AddNormalSpeedFile(const fs::path &p_filename, const std::string &p_zxfilename)
    {
        std::cout << "Processing normal speed file: " << p_filename << std::endl;
        // filename is tap/tzx file to be normal loaded into the ZX Spectrum.
        if (ToLower(p_filename.extension().string()) == ".tap")
        {
            AddNormalSpeedFile<TapLoader>(p_filename, m_spectrumloader, p_zxfilename);
        }
        else if (ToLower(p_filename.extension().string()) == ".tzx")
        {
            AddNormalSpeedFile<TzxLoader>(p_filename, m_spectrumloader, p_zxfilename);
        }
        else
        {
            throw std::runtime_error("Unknown file type for filename: " + p_filename.string() + " (extension not tap / tzx)");
        }
    }



    // Add/load zqloader.tap (to turboblocks) when not already done so.
    // throws when p_filename is not zqloader or could not be found
    void AddZqLoader(bool p_128_mode, const fs::path &p_filename)
    {
        if(!m_is_preloaded && !m_turboblocks.IsZqLoaderAdded())
        {
            auto filename = FindZqLoaderTapfile(p_128_mode, p_filename);
            m_turboblocks.AddZqLoader(filename);                 // zqloader.tap
        }
    }


    // Add/load given file (through turboblocks) to spectrum loader (as pulsers)
    void AddTurboSpeedFile(const fs::path &p_filename, const std::string &p_zxfilename)
    {
        if (ToLower(p_filename.extension().string()) == ".tap")
        {
            std::cout << "Processing tap file: " << p_filename << " (turbo speed)" << std::endl;
            AddFileToTurboBlocks<TapLoader>(p_filename, p_zxfilename);
        }
        else if (ToLower(p_filename.extension().string()) == ".tzx")
        {
            std::cout << "Processing tzx file: " << p_filename << " (turbo speed)" << std::endl;
            AddFileToTurboBlocks<TzxLoader>(p_filename, p_zxfilename);
        }
        else if (ToLower(p_filename.extension().string()) == ".z80" ||
                 ToLower(p_filename.extension().string()) == ".sna")
        {
            std::cout << "Processing snapshot file: " << p_filename << " (turbo speed)" << std::endl;
            AddSnapshotToTurboBlocks(p_filename);
        }
        else if (ToLower(p_filename.extension().string()) == ".bin" ||
                 p_filename == "testdata")
        {
            // reserved for Test
            extern uint16_t Test(TurboBlocks & p_blocks, const fs::path &p_filename);
            auto adr = Test(m_turboblocks, p_filename);
            AddZqLoader(false, m_normal_filename);
            m_turboblocks.Finalize(adr);
        }
        else if(!p_filename.empty())
        {
            throw std::runtime_error("Unknown file type for filename: " + p_filename.string() + " (extension not tap / tzx / z80)");
        }

        m_turboblocks.MoveToLoader(m_spectrumloader);
    }



    // Reads given (tap/tzx) file and add to given TurboBlocks so uses turbo speed.
    // (adds all blocks present in given file(after p_zxfilename) ).
    // TLoader is TapLoader or TzxLoader.
    // Finalize will already be called.
    template<class Tloader>
    void AddFileToTurboBlocks(const fs::path &p_filename, const std::string &p_zxfilename)
    {
        AddZqLoader(false, m_normal_filename);
        TapToTurboBlocks tab_to_turbo_blocks{ m_turboblocks };
        Tloader tap_or_tzx_loader;
        tap_or_tzx_loader.SetOnIncomingBlock([&](DataBlock p_block, std::string p_stringdata, int p_is_zqloader_tzx)
        {
            return tab_to_turbo_blocks.HandleIncomingBlock(std::move(p_block), p_stringdata, p_is_zqloader_tzx);
        });
        tap_or_tzx_loader.Load(p_filename, p_zxfilename);
        if (!tab_to_turbo_blocks.GetFromZqLoaderTzx())
        {
            if (m_turboblocks.size() != tab_to_turbo_blocks.GetNumberLoadCode())
            {
                std::cout << "<b>Warning: Number of found code blocks (" << m_turboblocks.size() << ") not equal to LOAD \"\" CODE statements in BASIC (" << tab_to_turbo_blocks.GetNumberLoadCode() << ")!</b>\n" << std::endl;
            }
            auto size = m_turboblocks.Finalize(GetLoaderParameters().when_done_return_to_basic ? 0 :
                                               GetLoaderParameters().when_done_call_usr == 0 ? tab_to_turbo_blocks.GetUsrAddress() :    // auto
                                               GetLoaderParameters().when_done_call_usr,
                                               tab_to_turbo_blocks.GetClearAddress());
            if (size == 0)
            {
                throw std::runtime_error("No blocks present in file: '" + p_filename.string() + "' that could be turboloaded (note: can only handle code blocks, not BASIC)");
            }
        }
    }



    // Add given snapshot file (z80/sna) to given TurboBlocks so uses turbo speed.
    // Finalize will already be called.
    void AddSnapshotToTurboBlocks(const fs::path &p_filename)
    {
        SnapShotLoader snapshotloader;
        snapshotloader.Load(p_filename);
        bool is_128_mode = !snapshotloader.Is48KSnapShot();
        AddZqLoader(is_128_mode, m_normal_filename);

        // Read file snapshotregs.bin (created by sjasmplus) -> regblock
        fs::path snapshot_regs_filename = FindZqLoaderTapfile(is_128_mode, m_normal_filename);
        snapshot_regs_filename.replace_filename("snapshotregs");
        snapshot_regs_filename.replace_extension("bin");
        DataBlock regblock = LoadFromFile(snapshot_regs_filename);
        snapshotloader.SetRegBlock(std::move(regblock)).MoveToTurboBlocks(m_turboblocks, GetLoaderParameters().loader_copy_start, GetLoaderParameters().use_fun_attribs);
        m_turboblocks.Finalize(snapshotloader.GetUsrAddress(), 0, snapshotloader.GetLastOut7ffd());
    }



    // Add given file (tap/tzx) to given SpectrumLoader so uses normal speed
    // TLoader is TapLoader or TzxLoader
    template<class Tloader>
    void AddNormalSpeedFile(const fs::path &p_filename, SpectrumLoader &p_spectrum_loader, const std::string &p_zxfilename)
    {
        Tloader tap_or_tzx_loader;
        tap_or_tzx_loader.SetOnIncomingBlock([&](DataBlock p_block, std::string, int)
        {
            p_spectrum_loader.AddLeaderPlusData(std::move(p_block), spectrum::tstate_quick_zero, 1750ms); // .AddPause(100ms);
            return false;
        });
        tap_or_tzx_loader.Load(p_filename, p_zxfilename);
    }



    void Check()
    {
        // also called when preload clicked, then 2nd file not needed to be present.
        if(FileIsZqLoader(m_normal_filename) && m_turbo_filename.empty() && !m_is_preloaded)
        {
            throw std::runtime_error(1 + &*R"(
When using zqloader.tap a 2nd filename is needed indicating the program to be turboloaded. A game for example.
This can be given at commandline or the 2nd filename at the dialog.
Else the ZX Spectrum will not do anything after loading the turbo loader, except waiting.
)");
        }
        std::error_code ec;
        if (fs::equivalent(GetOutputFilename(), m_turbo_filename, ec))
        {
            throw std::runtime_error(1 + &*R"(
Output file is the same file as the turbo file.
)");
        }
        if(m_spectrumloader.GetDurationInTStates() == 0)
        {
            throw std::runtime_error(1 + &*R"(
No files added. Nothing to do.
Please add a normal file and/or a turbo speed file.
)");
        }
    }


    // Determine output (wav/tzx) filename to write using earlier set action.
    // Can auto create output file name out-off earlier set turbo filename.
    fs::path GetOutputFilename() const
    {
        if (m_action == Action::write_wav || m_action == Action::write_tzx)
        {
            fs::path outputfilename = m_output_filename;
            if (outputfilename.parent_path().empty() && !m_turbo_filename.parent_path().empty())
            {
                outputfilename = m_turbo_filename.parent_path() / outputfilename;
            }
            if (outputfilename.extension().empty())
            {
                if (m_action == Action::write_wav)
                {
                    outputfilename.replace_extension("wav");
                }
                if (m_action == Action::write_tzx)
                {
                    outputfilename.replace_extension("tzx");
                }
            }
            if ((outputfilename.stem() == "*" || outputfilename.empty()) && !m_turbo_filename.empty())
            {
                auto keep = outputfilename.extension();
                outputfilename.replace_filename(m_turbo_filename.stem());   // this is replace_stem
                outputfilename.replace_extension(keep);
            }
            if (!outputfilename.empty())
            {
                return outputfilename;
            }
            if(m_output_filename.empty())
            {
                throw std::runtime_error("Could not determine output filename");
            }
        }
        return m_output_filename;
    }

    static std::ofstream OpenFileToWrite(const fs::path& p_filename, bool p_allow_overwrite)
    {
        if (!p_allow_overwrite && std::filesystem::exists(p_filename))
        {
            throw std::runtime_error("File to write (" + p_filename.string() + ") already exists. Please remove first.");
        }
        std::ofstream filewrite(p_filename, std::ios::binary);
        if (!filewrite)
        {
            throw std::runtime_error("Could not open file " + p_filename.string() + " for writing");
        }
        return filewrite;
    }



private:
    friend class ZQLoader;

    SpectrumLoader                          m_spectrumloader;
    TurboBlocks                             m_turboblocks{ m_loader_parameters};
    SampleSender                            m_sample_sender;

    fs::path                                m_exe_path;                           // s/a argv[0]
    Action                                  m_action                    = Action::play_audio;
    bool                                    m_is_busy                   = false;
    bool                                    m_is_preloaded              = false;
    DoneFun                                 m_OnDone;                             // callback when done
    std::chrono::milliseconds               m_time_needed{};
    std::chrono::steady_clock::time_point   m_start_time{};

private:
    static LoaderParameters                 m_loader_parameters;

    int                                     m_volume_left         = loader_defaults::volume_left;
    int                                     m_volume_right        = loader_defaults::volume_right;
    bool                                    m_allow_overwrite     = false; // see OpenFileToWrite
    fs::path                                m_normal_filename;             // usually zqloader.tap
    fs::path                                m_turbo_filename;
    fs::path                                m_output_filename;             // writing wav or tzx


}; // class ZQLoader::Impl


LoaderParameters     ZQLoader::Impl::m_loader_parameters;

ZQLoader::ZQLoader()
    :m_pimpl(new Impl())
{}



ZQLoader::~ZQLoader()
{}  // = default;



ZQLoader& ZQLoader::SetNormalFilename(fs::path p_filename, const std::string &p_zxfilename)
{
    m_pimpl->SetNormalFilename(std::move(p_filename), p_zxfilename);
    return *this;
}



ZQLoader& ZQLoader::SetTurboFilename(fs::path p_filename, const std::string &p_zxfilename)
{
    m_pimpl->SetTurboFilename(std::move(p_filename), p_zxfilename);
    return *this;
}



ZQLoader& ZQLoader::SetOutputFilename(fs::path p_filename, bool p_allow_overwrite)
{
    m_pimpl->SetOutputFilename(std::move(p_filename), p_allow_overwrite);
    return *this;
}

fs::path ZQLoader::GetOutputFilename() const
{
    return m_pimpl->GetOutputFilename();
}



ZQLoader& ZQLoader::SetVolume(int p_volume_left, int p_volume_right)
{
    m_pimpl->SetVolume(p_volume_left, p_volume_right);
    return *this;
}



ZQLoader& ZQLoader::SetSampleRate(uint32_t p_sample_rate)
{
    ZQLoader::Impl::m_loader_parameters.sample_rate = p_sample_rate;
    return *this;
}

ZQLoader& ZQLoader::SetCatchUp(bool p_catch_up)
{
    ZQLoader::Impl::m_loader_parameters.catch_up = p_catch_up;
    return *this;
}



ZQLoader& ZQLoader::SetBitLoopMax(int p_value)
{
    if (p_value)
    {
        ZQLoader::Impl::m_loader_parameters.bit_loop_max = p_value;
    }
    return *this;
}



ZQLoader& ZQLoader::SetZeroMax(int p_value)
{
    if (p_value)
    {
        ZQLoader::Impl::m_loader_parameters.zero_max = p_value;
    }
    return *this;
}



ZQLoader& ZQLoader::SetIoValues(int p_io_init_value, int p_io_xor_value)
{
    ZQLoader::Impl::m_loader_parameters.io_init_value = p_io_init_value;
    ZQLoader::Impl::m_loader_parameters.io_xor_value = (p_io_xor_value | 0b01000000);   // edge needs to be xored always (dialog does this too)
    return *this;
}



ZQLoader& ZQLoader::SetDurations(int p_zero_duration, int p_one_duration, int p_end_of_byte_delay)
{
    if (p_zero_duration != 0)
    {
        ZQLoader::Impl::m_loader_parameters.zero_duration = p_zero_duration;
    }
    if (p_one_duration != 0)
    {
        ZQLoader::Impl::m_loader_parameters.one_duration = p_one_duration;
    }
    ZQLoader::Impl::m_loader_parameters.end_of_byte_delay = p_end_of_byte_delay;      // can be zero as well
    return *this;
}



ZQLoader& ZQLoader::SetCompressionType(CompressionType p_compression_type)
{
    ZQLoader::Impl::m_loader_parameters.compression_type = p_compression_type;
    return *this;
}



ZQLoader& ZQLoader::SetDeCompressionSpeed(int p_kb_per_sec)
{
    if (p_kb_per_sec != 0)
    {
        ZQLoader::Impl::m_loader_parameters.decompression_speed = p_kb_per_sec;
    }
    return *this;
}



ZQLoader& ZQLoader::SetInitialWait(std::chrono::milliseconds p_initial_wait)
{
    ZQLoader::Impl::m_loader_parameters.initial_wait = p_initial_wait;
    return *this;
}



ZQLoader& ZQLoader::SetSpectrumClock(int p_spectrum_clock)
{
    m_pimpl->SetSpectrumClock(p_spectrum_clock);
    return *this;
}



ZQLoader& ZQLoader::SetUseStandaardSpeedForRom(bool p_to_what)
{
    m_pimpl->m_spectrumloader.SetUseStandaardSpeedForRom(p_to_what);
    return *this;
}



ZQLoader& ZQLoader::SetAction(Action p_what)
{
    m_pimpl->m_action = p_what;
    return *this;
}

ZQLoader::Action ZQLoader::GetAction() const
{
    return m_pimpl->m_action;
}


ZQLoader& ZQLoader::SetLoaderCopyTarget(uint16_t p_address)
{
    m_pimpl->SetLoaderCopyTarget(p_address);
    return *this;
}



ZQLoader& ZQLoader::SetLoaderCopyTarget(LoaderLocation p_where)
{
    if (p_where == LoaderLocation::automatic)
    {
        SetLoaderCopyTarget(0);
    }
    else if (p_where == LoaderLocation::screen)
    {
        SetLoaderCopyTarget(spectrum::screen::SCREEN_23RD);
    }
    return *this;
}



ZQLoader& ZQLoader::SetFunAttribs(bool p_value)
{
    ZQLoader::Impl::m_loader_parameters.use_fun_attribs = p_value;
    return *this;
}



ZQLoader& ZQLoader::SetWhenDoneDo(uint16_t p_value, bool p_return_to_basic)
{
    ZQLoader::Impl::m_loader_parameters.when_done_return_to_basic = p_return_to_basic;
    ZQLoader::Impl::m_loader_parameters.when_done_call_usr        = p_value;
    return *this;
}



ZQLoader& ZQLoader::Reset()
{
    m_pimpl->Reset();
    return *this;
}



/// Not threaded, (or wait for thread)
ZQLoader& ZQLoader::Run()
{
    m_pimpl->Run(false);
    return *this;
}



/// threaded (returns immidiately)
ZQLoader& ZQLoader::Start()
{
    m_pimpl->Run(true);
    return *this;
}



ZQLoader& ZQLoader::Stop()
{
    m_pimpl->Stop();
    return *this;
}



/// Wait until all data have send.
/// Note: at preloading fun attibutes this will probably
/// wait forever.
ZQLoader& ZQLoader::WaitUntilDone()
{
    m_pimpl->m_sample_sender.WaitUntilDone();
    return *this;
}



bool ZQLoader::IsBusy() const
{
    // return m_sample_sender.IsRunning();     // stays busy during preloading attribs
    // else not busy during fun attribs so cannot stop this.
    // else double check @ signalDone not working
    return m_pimpl->m_is_busy;
}



ZQLoader & ZQLoader::SetPreload()
{
    m_pimpl->SetPreload();
    return *this;
}



bool ZQLoader::IsPreLoaded() const
{
    return m_pimpl->m_is_preloaded;
}



ZQLoader& ZQLoader::PlayleaderTone()
{
    m_pimpl->PlayleaderTone();
    return *this;
}



// Time last action took
std::chrono::milliseconds ZQLoader::GetTimeNeeded() const
{
    return m_pimpl->m_time_needed;
}



std::chrono::milliseconds ZQLoader::GetCurrentTime() const
{
    return m_pimpl->GetCurrentTime();
}



std::chrono::milliseconds ZQLoader::GetEstimatedDuration() const
{
    return m_pimpl->GetEstimatedDuration();
}



int ZQLoader::GetDurationInTStates() const
{
    return m_pimpl->m_spectrumloader.GetDurationInTStates();
}



/// path to current zqloader.exe (this program)
/// (only to help find zqloader.tap)
ZQLoader &ZQLoader::SetExeFilename(fs::path p_filename)
{
    m_pimpl->m_exe_path = std::move(p_filename);
    return *this;
}



/// Set callback when done.
ZQLoader& ZQLoader::SetOnDone(DoneFun p_fun)
{
    m_pimpl->m_OnDone = std::move(p_fun);
    return *this;
}


/* static */
std::pair<uint32_t, std::string> ZQLoader::GetDeviceSampleRate()
{
    try
    {
        return SampleSender::GetDeviceSampleRate();
    }
    catch (...)
    {
        return {0, "--error--"};
    }
}

const LoaderParameters& ZQLoader::GetLoaderParameters()
{
    return ZQLoader::Impl::GetLoaderParameters();
}



void ZQLoader::Test()
{
    return m_pimpl->Test();
}



ZQLoader& ZQLoader::AddMemoryBlock(MemoryBlock p_block, uint16_t p_load_address)
{
    m_pimpl->AddMemoryBlock(std::move(p_block), p_load_address);
    return *this;
}



// static
bool ZQLoader::WriteTextToAttr(DataBlock& out_attr, const std::string& p_text, std::byte p_color, bool p_center, int p_col)
{
    return ::WriteTextToAttr(out_attr, p_text, p_color, p_center, p_col);
}



// File is a zqloader.tap file?
// static
bool ZQLoader::FileIsZqLoader(fs::path p_filename)
{
    return ToLower(p_filename.stem().string()).find("zqloader") == 0 || p_filename.empty() || p_filename.string()[0] == '[';
}



// static
void ZQLoader::Version(bool p_with_markup /* = false */)
{
    if(p_with_markup)
    {
        std::cout << "<b>";
    }
    std::cout << "ZQLoader version " << GetVersion() << std::endl;
    if(p_with_markup)
    {
        std::cout << "</b>";
    }
    std::cout << 1 + &*R"(
Copyright (c) 2026 Daan Scherft [Oxidaan].
https://github.com/oxidaan/zqloader
This project uses the MIT license. See LICENSE.txt for details.
    )" << std::endl;
}
