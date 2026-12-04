#include "StdHeader.h"
#include "PC88Opna.h"
using Chip = CPC88Opna;

static bool expansion;
static int peak;
static void check(bool ok, const char* context) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", context);
        std::exit(1);
    }
}

static void address(int addr) {
    if (expansion) Chip::WriteAddressSoundBoard2Upper(addr);
    else Chip::WriteAddressUpper(addr);
}

static void upper(int addr, int data) {
    address(addr);
    if (expansion) Chip::WriteDataSoundBoard2Upper(data);
    else Chip::WriteDataUpper(data);
}

static int readUpper(int addr) {
    address(addr);
    return expansion ? Chip::ReadDataSoundBoard2Upper() : Chip::ReadDataUpper();
}

static int status() {
    return expansion ? Chip::ReadStatusSoundBoard2Upper() : Chip::ReadStatusUpper();
}

static void setup() {
    Chip::Reset();
    peak = 0;
    upper(0x01, 0xc0);
    upper(0x09, 0xde);
    upper(0x0a, 0x24);
    upper(0x0b, 0xff);
    upper(0x10, 0x13);
    upper(0x10, 0x80);
}

static int waitFor(void (*advance)(int), int flag) {
    for (int clocks = 0; clocks <= 20000; ++clocks) {
        if ((status() & flag) != 0) return clocks;
        advance(1);
    }
    return -1;
}

static int cpuBrdy(void (*advance)(int)) {
    setup();
    upper(0x00, 0x80);
    upper(0x08, 0x77);
    check((status() & 0x28) == 0x20, "first CPU byte clears BRDY while active");
    int clocks = waitFor(advance, 0x08);
    upper(0x08, 0x77);
    check((status() & 0x08) == 0, "next CPU byte clears BRDY");
    check(waitFor(advance, 0x08) > clocks, "next CPU byte takes two nibbles");
    upper(0x00, 0);
    check((status() & 0x20) == 0, "CPU playback stops on START clear");
    return clocks;
}

static int dramEos(void (*advance)(int), int tickClocks, bool render) {
    setup();
    upper(0x00, 0x60);
    for (int i = 0; i < 4; ++i) {
        upper(0x08, i % 2 ? 0xff : 0x77);
        Chip::AdvanceClock(tickClocks);
    }
    upper(0x10, 0x80);
    upper(0x00, 0xa0);
    int clocks = waitFor(advance, 0x04);
    check((status() & 0x20) == 0, "DRAM playback ends at EOS");
    if (render) check(peak > 0, "DRAM playback produces PCM");
    return clocks;
}

static void portReads() {
    setup();
    for (int addr : {0x02, 0x0e, 0x40, 0xff}) {
        upper(addr, 0x5a);
        check(readUpper(addr) == 0xff, "unmapped upper register reads idle bus");
    }
    check(readUpper(0x0f) == 0x80, "PCM data still readable");
    check(readUpper(0x08) == 0, "ADPCM data still readable");
}

int main() {
    Chip::Initialize();
    for (bool sb2 : {false, true}) {
        expansion = sb2;
        Chip::SetSoundBoardMode(sb2 ? Chip::SOUNDBOARD_OPN_OPNA : Chip::SOUNDBOARD_OPNA);
        for (int clock : {4, 8}) {
            Chip::SetBaseClock(clock);
            const int tickClocks = 18 * clock;
            const int expectedBrdy = 7 * tickClocks;
            const int expectedEos = 56 * tickClocks;
            for (int rate : {22050, 44100, 48000, 96000}) {
                Chip::SetSampleRate(rate);
                Chip::SetSampleOutputCallback([](const int16_t* pcm, int n) {
                    for (int i = 0; i < 2*n; ++i) peak = std::max(peak, std::abs(pcm[i]));
                });
                portReads();
                int brdy = cpuBrdy(Chip::PassClock);
                int eos = dramEos(Chip::PassClock, tickClocks, true);
                check(brdy == expectedBrdy && eos == expectedEos, "flags on expected native ticks");
                Chip::SetSampleOutputCallback(NULL);
                check(cpuBrdy(Chip::PassClock) == brdy, "BRDY with no output callback");
                check(dramEos(Chip::AdvanceClock, tickClocks, false) == eos, "EOS with clock-only log path");
                std::printf("%s %d MHz, %d Hz: BRDY %d, EOS %d CPU clocks\n",
                    sb2 ? "SBII" : "OPNA", clock, rate, brdy, eos);
            }
        }
    }
}
