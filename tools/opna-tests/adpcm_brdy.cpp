#include "StdHeader.h"
#include "PC88Opna.h"
using Chip = CPC88Opna;

static bool expansionPort;

static void check(bool passed, const char* message) {
    if (!passed) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

static void writeUpper(int address, int data) {
    if (expansionPort) {
        Chip::WriteAddressSoundBoard2Upper(address);
        Chip::WriteDataSoundBoard2Upper(data);
    } else {
        Chip::WriteAddressUpper(address);
        Chip::WriteDataUpper(data);
    }
}

static int status() {
    return expansionPort ? Chip::ReadStatusSoundBoard2Upper() : Chip::ReadStatusUpper();
}

static void verifyStream(int baseClockMHz) {
    constexpr int ready = 0x08;
    constexpr int pcmBusy = 0x20;
    const int firstByteClocks = 126 * baseClockMHz;
    Chip::SetBaseClock(baseClockMHz);
    Chip::Reset();
    writeUpper(0x10, 0x17);
    writeUpper(0x10, 0x80);
    writeUpper(0x00, 0x80);
    writeUpper(0x01, 0xc0);
    writeUpper(0x09, 0xde);
    writeUpper(0x0a, 0x24);
    writeUpper(0x08, 0x77);
    Chip::AdvanceClock(firstByteClocks);
    check((status() & (ready | pcmBusy)) == (ready | pcmBusy), "first byte completes normally");
    check(Chip::IsOpnaInterruptRequest(), "first completed byte raises IRQ");

    writeUpper(0x10, 0x80);
    for (int clock = 0; clock < firstByteClocks * 10; ++clock) {
        Chip::AdvanceClock(1);
        check((status() & (ready | pcmBusy)) == pcmBusy, "BRDY stays clear while awaiting data");
        check(!Chip::IsOpnaInterruptRequest(), "no IRQ while awaiting data");
    }

    writeUpper(0x08, 0x35);
    Chip::AdvanceClock(firstByteClocks);
    check((status() & ready) == 0, "high nibble alone does not assert BRDY");
    check(!Chip::IsOpnaInterruptRequest(), "high nibble alone does not raise IRQ");
    Chip::AdvanceClock(firstByteClocks);
    check((status() & ready) != 0, "BRDY returns after second byte completes");
    check(Chip::IsOpnaInterruptRequest(), "IRQ returns after second byte completes");
    std::printf("PASS: %s at %d MHz\n", expansionPort ? "Sound Board II" : "OPNA", baseClockMHz);
}

int main() {
    Chip::Initialize();
    Chip::SetSampleRate(44100);
    for (bool expansion : {false, true}) {
        expansionPort = expansion;
        Chip::SetSoundBoardMode(expansion ? Chip::SOUNDBOARD_OPN_OPNA : Chip::SOUNDBOARD_OPNA);
        for (int mhz : {4, 8}) verifyStream(mhz);
    }
}
