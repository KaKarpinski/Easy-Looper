#include "MultiLooper.h"
#include "PadMapper.h"

#include <cmath>
#include <functional>
#include <iostream>

namespace
{
    int failures = 0;

    void expect (bool ok, const char* name)
    {
        std::cout << (ok ? "PASS: " : "FAIL: ") << name << '\n';
        failures += ok ? 0 : 1;
    }

    using S = MultiLooper::State;
    using Signal = std::function<float (long)>;

    struct Rig
    {
        MultiLooper looper;
        long t = 0;
        std::vector<float> out;

        // 1000 Hz, 120 BPM, 4/4: uderzenie = 500 próbek, takt = 2000.
        explicit Rig (bool freeMode = false, double maxSeconds = 20.0)
        {
            looper.settings.bpm = 120.0;
            looper.settings.clickOn = false;
            looper.settings.clickLevel = 0.0f;
            looper.settings.freeMode = freeMode;
            looper.prepare (1000.0, maxSeconds);
        }

        void runTo (long target, const Signal& in = [] (long) { return 0.0f; })
        {
            while (t < target)
            {
                const float x = in (t);
                float y = 0.0f;
                looper.process (&x, &y, 1);
                out.push_back (y);
                ++t;
            }
        }

        void press (int track) { looper.press (track); }
        S state (int track) { return looper.getState (track); }
    };
}

int main()
{
    {
        Rig r;
        r.press (0);
        r.runTo (1000);
        expect (r.state (0) == S::Armed, "count-in: A waits for the bar");
        r.runTo (2001);
        expect (r.state (0) == S::Recording, "recording starts on the bar");
        r.runTo (5800);
        r.press (0); // 200 próbek za wcześnie
        r.runTo (5900);
        expect (r.state (0) == S::Closing, "early stop waits for the bar");
        r.runTo (6001);
        expect (r.state (0) == S::Playing && r.looper.getLength (0) == 4000, "early stop gives exactly 2 bars");
    }
    {
        Rig r;
        const Signal ramp = [] (long t) { return (float) (t % 777) / 1000.0f; };
        r.press (0);
        r.runTo (4300, ramp);
        r.press (0); // 300 próbek za późno
        r.runTo (9000, ramp);
        expect (r.looper.getLength (0) == 2000, "late stop gives exactly 1 bar");
        bool same = true;
        for (long t = 4310; t < 5995; ++t)
            same = same && std::fabs (r.out[(size_t) t] - ramp (t - 2000)) < 1.0e-6f;
        expect (same, "loop plays back in phase after a late stop");
        bool periodic = true;
        for (long t = 6000; t < 7000; ++t)
            periodic = periodic && std::fabs (r.out[(size_t) t] - r.out[(size_t) t + 2000]) < 1.0e-6f;
        expect (periodic, "loop repeats every bar");

        r.press (1); // 9000: środek taktu, start na 10000
        r.runTo (9999, ramp);
        expect (r.state (1) == S::Armed, "B waits for the next bar");
        r.runTo (13900, ramp);
        r.press (1);
        r.runTo (14100, ramp);
        expect (r.looper.getLength (1) == 4000 && r.state (1) == S::Playing, "B is a multiple of the bar");
        r.runTo (16100, ramp);
        r.press (2); // 100 próbek po takcie: start wstecz
        r.runTo (17900, ramp);
        r.press (2);
        r.runTo (18500, ramp);
        r.looper.clear (0);
        r.looper.clear (1);
        r.runTo (19000, ramp);
        expect (std::fabs (r.out[18900] - ramp (16900)) < 1.0e-6f, "late start keeps audio from the bar line");
        r.runTo (20100, ramp);
        expect (std::fabs (r.out[20050] - ramp (16050)) < 1.0e-6f, "audio before the late press is recovered");
    }
    {
        // Muzyk gra równo z tym, co słyszy; wejście dociera 30 próbek później.
        Rig r;
        r.looper.settings.latencySamples = 30;
        const Signal hit = [] (long t) { return t == 2500 + 30 ? 1.0f : 0.0f; };
        r.press (0);
        r.runTo (3900, hit);
        r.press (0);
        r.runTo (6000, hit);
        expect (r.out[4500] == 1.0f && r.out[4530] == 0.0f, "latency is compensated");
    }
    {
        Rig r (true);
        r.runTo (100);
        r.press (0);
        r.runTo (1333);
        r.press (0);
        r.runTo (1400);
        expect (r.state (0) == S::Playing && r.looper.getLength (0) == 1233, "free: A sets the length");
        r.runTo (2000);
        r.press (1);
        r.runTo (2570);
        expect (r.state (1) == S::Recording, "free: B starts with A's loop");
        r.runTo (5000);
        r.press (1);
        r.runTo (5100);
        expect (r.looper.getLength (1) == 2466, "free: B is a multiple of A");
    }
    {
        Rig r (true);
        r.press (0);
        r.runTo (1000);
        r.press (1);
        r.runTo (1001);
        expect (r.state (0) == S::Playing && r.state (1) == S::Recording, "free: B closes A and records");
    }
    {
        Rig r;
        r.press (0);
        r.runTo (3900);
        r.press (0);
        r.runTo (5000);
        r.press (0);
        r.runTo (6000);
        expect (r.state (0) == S::Stopping, "third press waits for the end of the lap");
        r.runTo (6001);
        expect (r.state (0) == S::Stopped, "stop happens exactly on the new lap");
        r.runTo (6500);
        r.press (0);
        r.runTo (6501);
        expect (r.state (0) == S::Playing, "start is immediate when nothing plays");
        r.runTo (7000);
        r.press (0);
        r.runTo (7500);
        r.press (0);
        r.runTo (9000);
        expect (r.state (0) == S::Playing, "second press cancels a prepared stop");
        r.press (0);
        r.runTo (9200);
        r.press (0);
        r.runTo (9201);
        expect (r.state (0) == S::Empty && ! r.looper.isRunning(), "double tap clears and stops the clock");
    }
    {
        // A = 1 takt, B = 2 takty (6000–10000), C = 1 takt: zmiany wchodzą razem na okrążeniu B.
        Rig r;
        const Signal one = [] (long) { return 0.1f; };
        r.press (0);
        r.runTo (3900, one);
        r.press (0);
        r.runTo (5900, one);
        r.press (1);
        r.runTo (9900, one);
        r.press (1);
        r.runTo (11900, one);
        r.press (2);
        r.runTo (13900, one);
        r.press (2);
        r.runTo (14500, one);
        r.press (0);
        r.runTo (16500, one);
        r.press (2);
        r.runTo (18000, one);
        expect (r.state (0) == S::Stopping && r.state (2) == S::Stopping, "two stops stay prepared");
        expect (std::fabs (r.out[17999] - 0.3f) < 1.0e-4f, "prepared tracks still sound until the lap ends");
        r.runTo (18001, one);
        expect (r.state (0) == S::Stopped && r.state (2) == S::Stopped && r.state (1) == S::Playing, "both stop together");
        r.runTo (18100, one);
        expect (std::fabs (r.out[18050] - 0.1f) < 1.0e-4f, "only B sounds afterwards");
        r.press (0);
        r.runTo (19000, one);
        r.press (1); // zamiana: A wchodzi, B schodzi
        r.runTo (22000, one);
        expect (r.state (0) == S::Starting && r.state (1) == S::Stopping, "a swap can be prepared");
        r.runTo (22001, one);
        expect (r.state (0) == S::Playing && r.state (1) == S::Stopped, "swap happens on the same sample");
    }
    {
        // Zmiana urządzenia: A = 1 takt, B = 2 takty, sinus o pełnej liczbie okresów na takt.
        Rig r;
        const Signal sine = [] (long t) { return 0.3f * std::sin ((float) (t % 2000) * 6.2831853f * 20.0f / 2000.0f); };
        r.press (0);
        r.runTo (3900, sine);
        r.press (0);
        r.runTo (5900, sine);
        r.press (1);
        r.runTo (9900, sine);
        r.press (1);
        r.runTo (12500, sine);
        const auto before = r.out;
        r.looper.changeSampleRate (1000.0);
        r.runTo (14500);
        bool same = true;
        for (size_t t = 12500; t < 14000; ++t)
            same = same && std::fabs (r.out[t] - before[t - 2000]) < 1.0e-5f;
        expect (same && r.state (0) == S::Playing && r.state (1) == S::Playing, "same-rate device change keeps loops playing");

        r.looper.changeSampleRate (1470.0); // proporcja 44,1 -> 64,8 kHz
        expect (r.looper.getLength (0) == 2940 && r.looper.getLength (1) == 5880, "lengths follow the new rate");
        const size_t from = r.out.size();
        r.runTo (r.t + 2940);
        float worst = 0.0f;
        for (int i = 0; i < 2900; ++i) // faza zachowana: 500 próbek w takcie, w starej skali
        {
            const double old = 500.0 + i / 1.47;
            const float ideal = 0.6f * (float) std::sin (old * 6.283185307179586 * 20.0 / 2000.0);
            worst = std::max (worst, std::fabs (r.out[from + (size_t) i] - ideal));
        }
        expect (worst < 0.01f, "resampled loops keep pitch, level and phase");

        r.looper.changeSampleRate (1000.0);
        expect (r.looper.getLength (0) == 2000 && r.looper.getLength (1) == 4000, "going back restores the original length");
        r.press (0);
        r.runTo (r.t + 4001);
        expect (r.state (0) == S::Stopped && r.state (1) == S::Playing, "prepared stop still works after the change");
        r.press (2);
        r.runTo (r.t + 2001);
        expect (r.state (2) == S::Recording, "recording works after the change");
        r.looper.changeSampleRate (1470.0);
        expect (r.state (2) == S::Empty && r.state (1) == S::Playing, "only the unfinished take is dropped");
        r.looper.clearAll();
        r.runTo (r.t + 1);
        expect (! r.looper.isRunning(), "clear all still works");
    }
    {
        // A = 1 takt, B = 3 takty zaczęte takt dalej. Eksport ma odpowiadać temu, co słychać od początku B.
        Rig r;
        const Signal noise = [] (long t) { return (float) ((t * 7919) % 1000) / 4000.0f; };
        r.press (0);
        r.runTo (3900, noise);
        expect (! r.looper.hasFinishedLoop() && r.looper.exportTracks()[0].audio.empty(), "unfinished take is not exported");
        r.press (0);
        r.runTo (5900, noise);
        r.press (1);
        r.runTo (11900, noise);
        r.press (1);
        r.runTo (13900, noise);
        r.press (2); // C jeszcze się nagrywa
        r.runTo (18000);
        const auto e = r.looper.exportTracks();
        expect (e[0].units == 1 && e[1].units == 3 && e[2].audio.empty() && e[3].audio.empty(), "only finished loops are exported");
        const long lap = r.t; // 18000 = początek okrążenia B
        r.runTo (lap + 6000);
        bool same = e[0].audio.size() == 2000 && e[1].audio.size() == 6000;
        for (size_t i = 0; same && i < 6000; ++i)
            same = std::fabs (r.out[(size_t) lap + i] - e[0].audio[i % 2000].l - e[1].audio[i].l) < 1.0e-5f;
        expect (same, "exported files line up exactly like the live mix");
        r.looper.changeSampleRate (480.0);
        const auto low = r.looper.exportTracks();
        expect (low[1].sampleRate == 1000.0 && low[1].audio == e[1].audio, "export keeps the original quality after a device change");
    }
    {
        // A = 2 takty, B = 4 takty zaczęte w połowie A: A musi zostać obrócone.
        Rig r;
        const Signal steps = [] (long t) { return (float) (t / 2000) / 100.0f; };
        r.press (0);
        r.runTo (5900, steps);
        r.press (0);
        r.runTo (7900, steps);
        r.press (1);
        r.runTo (15900, steps);
        r.press (1);
        r.runTo (17000, steps);
        const auto e = r.looper.exportTracks();
        expect (e[0].units == 2 && std::fabs (e[0].audio[1000].l - 0.02f) < 1.0e-6f
                    && std::fabs (e[1].audio[1000].l - 0.04f) < 1.0e-6f, "shifted loops are rotated to a common start");
    }
    {
        // Zapis i otwarcie, także na urządzeniu o innej częstotliwości.
        Rig r;
        const Signal sine = [] (long t) { return 0.3f * std::sin ((float) (t % 2000) * 6.2831853f * 20.0f / 2000.0f); };
        r.press (0);
        r.runTo (3900, sine);
        r.press (0);
        r.runTo (5900, sine);
        r.press (1);
        r.runTo (11900, sine);
        r.press (1);
        r.runTo (12500, sine);
        auto saved = r.looper.exportTracks();
        saved[0].playing = false;

        Rig q;
        q.press (3);
        q.runTo (3000);
        q.looper.importTracks (saved);
        q.runTo (9000);
        bool same = true;
        for (size_t i = 0; i < 6000; ++i)
            same = same && (i < 10 || std::fabs (q.out[3000 + i] - saved[1].audio[i].l) < 1.0e-6f);
        expect (same && q.state (0) == S::Stopped && q.state (1) == S::Playing && q.state (3) == S::Empty, "opened session replaces tracks and plays");
        const auto again = q.looper.exportTracks();
        expect (again[0].audio == saved[0].audio && again[1].audio == saved[1].audio, "save after open is lossless");
        q.press (2);
        q.runTo (9500);
        expect (q.state (2) == S::Recording, "a new take joins the opened session on the bar");

        Rig z;
        z.looper.changeSampleRate (1470.0);
        z.looper.importTracks (saved);
        expect (z.looper.getLength (0) == 2940 && z.looper.getLength (1) == 8820
                    && z.looper.exportTracks()[1].audio == saved[1].audio, "session opens at another sample rate");

        Rig f (true);
        f.looper.importTracks (saved);
        expect (f.looper.getLength (1) == 6000 && std::fabs (f.looper.getUnits (1) - 3.0) < 1.0e-9, "free session takes the unit from the file");
    }
    {
        MultiLooper l;
        l.settings.bpm = 120.0;
        l.settings.clickLevel = 0.0f;
        l.prepare (1000.0, 20.0);
        l.press (0);
        float a = 0, b = 0;
        const float left = 0.2f, right = -0.4f;
        for (int t = 0; t < 7000; ++t)
        {
            if (t == 3900)
                l.press (0);
            l.process (&left, &right, &a, &b, 1);
        }
        expect (std::fabs (a - 0.2f) < 1.0e-6f && std::fabs (b + 0.4f) < 1.0e-6f, "stereo channels stay separate");
    }
    {
        // DAW: 120 BPM, takt = 2000 próbek, bloki po 100.
        Rig r;
        long song = 700; // projekt jest już 700 próbek w takcie
        bool playing = true;
        const Signal saw = [] (long t) { return (float) (t % 2000) / 4000.0f; };
        const auto daw = [&] (long samples)
        {
            for (long done = 0; done < samples; done += 100)
            {
                r.looper.setHost (playing, (double) (song % 2000));
                r.runTo (r.t + 100, saw);
                song += playing ? 100 : 0;
            }
        };
        daw (300);
        r.press (0);
        daw (900);
        expect (r.state (0) == S::Armed, "daw: recording waits for the project's bar, no count-in");
        daw (200);
        expect (r.state (0) == S::Recording, "daw: recording starts on the project's bar");
        daw (1700);
        r.press (0);
        daw (300);
        expect (r.state (0) == S::Playing && r.looper.getLength (0) == 2000, "daw: loop is one project bar");

        song = 12345 * 100; // skok w projekcie w inne miejsce taktu
        daw (1500);
        const auto inBar = [&] { return (float) (song % 2000) / 2000.0f; };
        expect (std::fabs (r.looper.getProgress (0) - inBar()) < 0.001f, "daw: loop realigns after a jump");

        playing = false;
        daw (500);
        expect (r.state (0) == S::Stopped && r.looper.isHeld (0) && r.out.back() == 0.0f, "daw: stop silences the loops");
        playing = true;
        song = 8300;
        daw (500);
        expect (r.state (0) == S::Playing && std::fabs (r.looper.getProgress (0) - inBar()) < 0.001f, "daw: play resumes in phase");

        r.press (0);
        daw (2000);
        expect (r.state (0) == S::Stopped, "daw: pad stops the loop");
        playing = false;
        daw (500);
        playing = true;
        song = 0;
        daw (500);
        expect (r.state (0) == S::Stopped, "daw: a loop stopped by the pad stays stopped");
        r.press (0);
        daw (1400);
        expect (r.state (0) == S::Starting, "daw: restart waits for the bar");
        daw (300);
        expect (r.state (0) == S::Playing && std::fabs (r.looper.getProgress (0) - inBar()) < 0.001f, "daw: restart lands on the bar");

        r.looper.settings.bpm = 90.0; // inne tempo projektu: nie szarpiemy loopem
        const float before = r.looper.getProgress (0);
        daw (2000);
        expect (std::fabs (r.looper.getProgress (0) - before) < 0.001f, "daw: tempo change does not disturb loops");

        Rig p;
        auto saved = r.looper.exportTracks();
        p.looper.importTracks (saved, false);
        p.looper.setHost (false, 0.0);
        p.runTo (100);
        expect (p.state (0) == S::Stopped && p.looper.isHeld (0), "daw: opened project stays silent");
        p.looper.setHost (true, 0.0);
        p.runTo (200);
        expect (p.state (0) == S::Playing, "daw: opened project plays with the transport");
    }
    {
        Rig r (false, 5.0);
        r.press (0);
        r.runTo (7000);
        expect (r.state (0) == S::Playing && r.looper.getLength (0) == 4000, "full buffer closes on a whole bar");
    }
    {
        Rig r;
        const Signal sine = [] (long t) { return 0.5f * std::sin ((float) t * 0.0123f); };
        r.press (0);
        r.runTo (3900, sine);
        r.press (0);
        r.runTo (12000, sine);
        float jump = 0.0f;
        for (size_t t = 5000; t < 11999; ++t)
            jump = std::max (jump, std::fabs (r.out[t + 1] - r.out[t]));
        expect (jump < 0.25f, "loop seam is smoothed");
    }
    {
        // Zmiana tempa po nagraniu: 48 kHz, 120 -> 100 -> 60 -> 120 BPM.
        constexpr double rate = 48000.0, pi2 = 6.283185307179586;
        const auto level = [] (const std::vector<Frame>& a, double hz) // amplituda składowej hz
        {
            double re = 0.0, im = 0.0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                re += a[i].l * std::cos (pi2 * hz * (double) i / rate);
                im += a[i].l * std::sin (pi2 * hz * (double) i / rate);
            }
            return 2.0 * std::sqrt (re * re + im * im) / (double) a.size();
        };
        const auto jump = [] (const std::vector<Frame>& a) // największy skok, razem ze szwem
        {
            float most = 0.0f;
            for (size_t i = 0; i < a.size(); ++i)
                most = std::max (most, std::fabs (a[(i + 1) % a.size()].l - a[i].l));
            return most;
        };
        const auto firstHit = [] (const std::vector<Frame>& a, size_t from)
        {
            while (from < a.size() && std::fabs (a[from].l) < 0.15f)
                ++from;
            return (double) from / rate;
        };

        MultiLooper::ExportedTrack tone, hits;
        tone.sampleRate = hits.sampleRate = rate;
        tone.playing = hits.playing = true;
        tone.units = 1;
        hits.units = 2;
        tone.audio.resize (96000);
        hits.audio.resize (192000);
        for (size_t i = 0; i < tone.audio.size(); ++i)
            tone.audio[i].l = tone.audio[i].r = 0.5f * (float) std::sin (pi2 * 440.0 * (double) i / rate);
        for (size_t beat = 0; beat < 8; ++beat) // uderzenia na każdą ćwierćnutę
            for (size_t i = 0; i < 4800; ++i)
                hits.audio[beat * 24000 + i].l = 0.8f * (float) (std::sin (pi2 * 900.0 * (double) i / rate) * std::exp (-(double) i / 800.0));

        MultiLooper l;
        l.settings.bpm = 120.0;
        l.settings.clickOn = false;
        l.prepare (rate);
        l.importTracks ({ tone, hits, {}, {} });
        std::vector<float> in (512), outL (512), outR (512);
        const auto run = [&] (int blocks) { while (blocks-- > 0) l.process (in.data(), in.data(), outL.data(), outR.data(), 512); };
        run (130);

        const float before = l.getProgress (1);
        const auto signature = l.contentSignature();
        expect (l.canChangeTempo() && ! l.isTempoChanged() && l.applyTempo (l.renderTempo (100.0, false)), "tempo: 120 -> 100 accepted");
        run (1);
        expect (l.getLength (0) == 115200 && l.getLength (1) == 230400 && l.getUnits (1) == 2.0, "tempo: loops stay whole bars");
        expect (std::fabs (l.getProgress (1) - before) < 0.004f, "tempo: position in the lap is kept");
        expect (l.contentSignature() != signature && l.isTempoChanged() && l.getGrid().bpm == 100.0, "tempo: change is visible for saving");

        for (double bpm : { 100.0, 60.0, 200.0 })
        {
            expect (l.applyTempo (l.renderTempo (bpm, false)), "tempo: change accepted");
            const auto e = l.exportTracks();
            const double beat = 60.0 / bpm;
            std::cout << "  " << bpm << " BPM: 440 Hz = " << level (e[0].audio, 440.0) << ", skok " << jump (e[0].audio) << ", uderzenia";
            double worst = 0.0;
            for (int b = 1; b < 8; ++b)
            {
                const double at = firstHit (e[1].audio, (size_t) ((b - 0.3) * beat * rate)) - b * beat;
                std::cout << ' ' << std::round (at * 10000.0) / 10.0;
                worst = std::max (worst, std::fabs (at));
            }
            std::cout << " ms\n";
            expect (level (e[0].audio, 440.0) > 0.4, "tempo: pitch and level are kept");
            expect (jump (e[0].audio) < 0.04f, "tempo: seam does not click");
            expect (worst < 0.02, "tempo: hits stay on the beat");
        }

        expect (l.applyTempo (l.renderTempo (60.0, true)), "tempo: tape mode");
        auto e = l.exportTracks();
        expect (level (e[0].audio, 220.0) > 0.49 && level (e[0].audio, 440.0) < 0.01, "tempo: tape at half speed is an octave down");
        expect (e[0].original == tone.audio, "tempo: export carries the original");

        MultiLooper other; // zapis i otwarcie na innym urządzeniu
        other.settings.bpm = 60.0;
        other.settings.tape = true;
        other.prepare (44100.0);
        other.importTracks (e);
        other.changeSampleRate (rate);
        expect (other.isTempoChanged() && other.getLength (0) == 192000, "tempo: reopened session keeps the new tempo");
        expect (other.applyTempo (other.renderTempo (120.0, true)) && other.exportTracks()[0].audio == tone.audio, "tempo: reopened session returns to the original");

        l.changeSampleRate (44100.0);
        l.changeSampleRate (rate);
        expect (l.applyTempo (l.renderTempo (120.0, false)) && ! l.isTempoChanged(), "tempo: back to 120");
        e = l.exportTracks();
        expect (e[0].audio == tone.audio && e[1].audio == hits.audio, "tempo: going back is lossless");

        auto late = l.renderTempo (90.0, false);
        l.press (2);
        run (1);
        expect (! l.canChangeTempo() && l.renderTempo (90.0, false).unit == 0, "tempo: blocked while recording");
        expect (! l.applyTempo (std::move (late)) && l.getLength (0) == 96000, "tempo: recording that started meanwhile wins");
        l.clear (2);
        run (1);
        late = l.renderTempo (90.0, false);
        l.clear (0);
        run (1);
        expect (l.applyTempo (std::move (late)) && l.getState (0) == S::Empty && l.getLength (1) == 256000, "tempo: channel cleared meanwhile stays cleared");

        l.duck (true);
        run (3);
        expect (*std::max_element (outL.begin(), outL.end()) == 0.0f, "tempo: ducking silences the output");
        l.duck (false);
    }
    {
        // Po zmianie tempa nowy kanał nagrywa się w nowym tempie i później skaluje razem z resztą.
        Rig r;
        r.press (0);
        r.runTo (3900);
        r.press (0);
        r.runTo (4300);
        expect (r.looper.applyTempo (r.looper.renderTempo (60.0, true)), "tempo: Rig change");
        r.runTo (4400);
        r.press (1);
        r.runTo (14000);
        r.press (1);
        r.runTo (16500);
        expect (r.looper.getLength (0) == 4000 && r.looper.getLength (1) % 4000 == 0 && r.state (1) == S::Playing, "tempo: new channel uses the new bar");
        const int length = r.looper.getLength (1);
        expect (r.looper.applyTempo (r.looper.renderTempo (120.0, true)) && r.looper.getLength (0) == 2000 && r.looper.getLength (1) == length / 2,
                "tempo: channels recorded at different tempos scale together");
    }
    {
        // Spacja: wszystko staje od razu i wraca razem od początku.
        Rig r;
        const Signal one = [] (long t) { return t < 9000 ? 0.25f : 0.0f; };
        r.press (0);
        r.runTo (3900, one);
        r.press (0);
        r.runTo (4300, one);
        r.press (1);
        r.runTo (6500, one);
        r.looper.toggleAll();
        r.runTo (6600, one);
        expect (r.state (1) == S::Recording && r.state (0) == S::Playing, "space: ignored while recording");
        r.runTo (9900, one);
        r.press (1);
        r.runTo (10700, one);
        expect (r.looper.getLength (0) == 2000 && r.looper.getLength (1) == 4000, "space: setup");
        r.looper.toggleAll();
        r.runTo (10720, one);
        expect (r.state (0) == S::Stopped && r.state (1) == S::Stopped && r.out.back() == 0.0f, "space: stops everything at once");
        r.runTo (11234, one);
        expect (r.looper.getBeat() == 0, "space: beat indicator stops");
        r.looper.toggleAll();
        r.runTo (11235, one);
        expect (r.state (0) == S::Playing && r.state (1) == S::Playing && r.looper.getProgress (0) < 0.001f && r.looper.getProgress (1) < 0.001f,
                "space: starts everything from the beginning");
        expect (r.looper.getBeat() == 1, "space: beat indicator restarts on the first beat");

        r.runTo (12000, one);
        r.press (1);
        r.runTo (15300, one);
        expect (r.state (1) == S::Stopped && r.state (0) == S::Playing, "space: B stopped by the pad");
        r.looper.toggleAll();
        r.runTo (15400, one);
        r.looper.toggleAll();
        r.runTo (15500, one);
        expect (r.state (0) == S::Playing && r.state (1) == S::Stopped, "space: a loop stopped by the pad stays stopped");
        r.press (0);
        r.runTo (17500, one);
        expect (r.state (0) == S::Stopped && r.looper.getBeat() > 0, "pad: beat indicator keeps running when all were stopped one by one");
        r.looper.toggleAll();
        r.runTo (17600, one);
        expect (r.state (0) == S::Playing && r.state (1) == S::Playing, "space: starts all when all were stopped one by one");

        // Głośność kanałów: każdy osobno, zmiana bez skoku.
        r.runTo (17800, one);
        expect (std::fabs (r.out.back() - 0.5f) < 1.0e-4f, "level: both channels at 0 dB");
        r.looper.settings.trackLevels[1] = 0.0f;
        r.runTo (17900, one);
        expect (std::fabs (r.out.back() - 0.25f) < 1.0e-4f, "level: B silenced, A untouched");
        r.looper.settings.trackLevels[0] = 2.0f;
        r.runTo (18000, one);
        expect (std::fabs (r.out.back() - 0.5f) < 1.0e-4f, "level: A boosted by 6 dB");
        float jump = 0.0f;
        for (size_t t = 17801; t < 18000; ++t)
            jump = std::max (jump, std::fabs (r.out[t] - r.out[t - 1]));
        expect (jump <= 0.0501f, "level: change is a ramp"); // przy 1000 Hz rampa 5 ms to 5 próbek
        expect (std::fabs (r.looper.exportTracks()[0].audio[500].l - 0.25f) < 1.0e-4f, "level: recording itself is unchanged");
    }
    {
        // Pauza spacją, potem pedał: wskaźnik rusza razem z kanałem i nowym nagraniem.
        for (int pad : { 0, 1 })
        {
            Rig r;
            r.press (0);
            r.runTo (3900);
            r.press (0);
            r.runTo (4300);
            r.looper.toggleAll();
            r.runTo (5000);
            expect (r.looper.getBeat() == 0, "space: indicator is off before the pad");
            r.press (pad);
            r.runTo (5001);
            expect (r.looper.getBeat() > 0, pad == 0 ? "pad: indicator resumes with the loop" : "pad: indicator resumes with a new recording");
        }
    }
    {
        // Zapis z prawdziwego pedału: A w parach, B–D pojedynczo.
        PadMapper m;
        int a = 0, others = 0;
        for (double ms : { 97290.2, 97573.7, 107369.8, 110145.3, 111853.2, 112004.3, 112400.8, 112528.1,
                           112979.2, 113114.4, 113548.5, 113668.2, 114136.4, 114254.0 })
            a += m.process (0xB0, 1, 1, ms).has_value() ? 1 : 0;
        for (int v : { 2, 3, 4 })
            others += m.process (0xB0, 1, v, 1000.0 * v) == std::optional<int> (v - 1) ? 1 : 0;
        expect (a == 7, "recorded pedal log: 14 A messages are 7 presses");
        expect (others == 3, "recorded pedal log: B, C, D fire once each");
        expect (m.process (0xB0, 21, 127, 0) == std::optional<int> (1), "factory mode press");
        expect (! m.process (0xB0, 21, 0, 0), "factory mode release is ignored");
        m.learn (2);
        expect (! m.process (0x90, 60, 90, 0), "learn consumes the press");
        expect (m.process (0x90, 60, 50, 0) == std::optional<int> (2), "learned note works at any velocity");
    }

    std::cout << (failures == 0 ? "All tests passed\n" : "SOME TESTS FAILED\n");
    return failures == 0 ? 0 : 1;
}
