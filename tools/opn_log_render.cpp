////////////////////////////////////////////////////////////
// OPN/OPNA register log renderer
//
// Replays CSV logs produced by X88_OPN_LOG and writes a stereo WAV.

#include "StdHeader.h"
#include "PC88Opna.h"

#include <errno.h>
#include <limits.h>
#include <limits>

struct SEvent {
	long long nTick;
	char chEvent;
	int nAddress;
	int nData;
};

static std::vector<int16_t> g_samples;
static std::string g_rhythmDir;
constexpr int kWavChannels = 2;
constexpr int kWavFrameBytes = kWavChannels * sizeof(int16_t);
constexpr int kRiffOverheadBytes = 36; // RIFF size excluding PCM payload.

static FILE* OpenRhythmSample(const std::string& strName) {
	return fopen((g_rhythmDir + "/" + strName).c_str(), "rb");
}

static void OnSamples(const int16_t* pSamples, int nFrames) {
	if ((pSamples == NULL) || (nFrames <= 0)) {
		return;
	}
	g_samples.insert(g_samples.end(), pSamples, pSamples + nFrames * kWavChannels);
}

static bool ParseHexByte(const char* psz, int& nValue) {
	if ((psz == NULL) || (*psz == '\0')) {
		return false;
	}
	char* pszEnd = NULL;
	errno = 0;
	long n = strtol(psz, &pszEnd, 16);
	if (errno != 0 || pszEnd == psz || *pszEnd != '\0' || n < 0 || n > 0xFF) {
		return false;
	}
	nValue = (int)n;
	return true;
}

static bool ParseTick(const char* psz, long long& nTick) {
	char* pszEnd = NULL;
	errno = 0;
	nTick = strtoll(psz, &pszEnd, 10);
	return errno == 0 && pszEnd != psz && nTick >= 0 &&
		pszEnd[strspn(pszEnd, " \t\r\n")] == '\0';
}

static char* TrimLogField(char* psz) {
	const char szWhitespace[] = " \t\r\n";
	psz += strspn(psz, szWhitespace);
	size_t nLength = strlen(psz);
	while (nLength > 0 && strchr(szWhitespace, psz[nLength - 1]) != NULL) {
		--nLength;
	}
	psz[nLength] = '\0';
	return psz;
}

static bool SplitLogRow(char* psz, char** apszFields, int nColumns) {
	for (int n = 0; n < nColumns; ++n) {
		char* pszComma = strchr(psz, ',');
		if ((pszComma != NULL) != (n + 1 < nColumns)) {
			return false;
		}
		if (pszComma != NULL) {
			*pszComma = '\0';
		}
		apszFields[n] = TrimLogField(psz);
		if (apszFields[n][0] == '\0') {
			return false;
		}
		if (pszComma != NULL) {
			psz = pszComma + 1;
		}
	}
	return true;
}

static bool LoadLog(const char* pszPath, std::vector<SEvent>& events,
	int& nLogRate, int& nLoggedCpuMhz)
{
	FILE* fp = fopen(pszPath, "rb");
	if (fp == NULL) {
		fprintf(stderr, "failed to open log: %s\n", pszPath);
		return false;
	}
	char szLine[512];
	const char szRatePrefix[] = "# sample_rate=";
	const char szCpuPrefix[] = "# cpu_clock_mhz=";
	const char szLegacyVgmHeader[] = "# VGM register writes at 44100 frames/s";
	int nLine = 0;
	bool bSawReset = false;
	while (fgets(szLine, sizeof(szLine), fp) != NULL) {
		nLine++;
		if (strchr(szLine, '\n') == NULL && !feof(fp)) {
			fprintf(stderr, "log line %d is too long\n", nLine);
			fclose(fp);
			return false;
		}
		char* p = TrimLogField(szLine);
		if (strncmp(p, szRatePrefix, sizeof(szRatePrefix) - 1) == 0) {
			long long nRate;
			if (!ParseTick(p + sizeof(szRatePrefix) - 1, nRate) ||
				nRate <= 0 || nRate > std::numeric_limits<int>::max())
			{
				fprintf(stderr, "bad sample rate on line %d\n", nLine);
				fclose(fp);
				return false;
			}
			nLogRate = (int)nRate;
		} else if (strncmp(p, szCpuPrefix, sizeof(szCpuPrefix) - 1) == 0) {
			long long nClockMhz;
			if (!events.empty() || nLoggedCpuMhz != 0 ||
				!ParseTick(p + sizeof(szCpuPrefix) - 1, nClockMhz) ||
				nClockMhz < 4 || nClockMhz > 8)
			{
				fprintf(stderr, "bad CPU clock header on line %d\n", nLine);
				fclose(fp);
				return false;
			}
			nLoggedCpuMhz = (int)nClockMhz;
		} else if (strcmp(p, "# reset") == 0) {
			bSawReset = true;
		} else if (strncmp(p, szLegacyVgmHeader, sizeof(szLegacyVgmHeader) - 1) == 0) {
			nLogRate = 44100;
		}
		if (*p == '\0' || *p == '#') {
			continue;
		}
		if (bSawReset) {
			fprintf(stderr, "log contains writes across a reset; use one capture per reset\n");
			fclose(fp);
			return false;
		}
		char* apszFields[5];
		const bool bHasClock = nLoggedCpuMhz != 0;
		if (!SplitLogRow(p, apszFields, bHasClock? 5: 4)) {
			fprintf(stderr, "bad log line %d\n", nLine);
			fclose(fp);
			return false;
		}
		long long nTick;
		if (!ParseTick(apszFields[0], nTick)) {
			fprintf(stderr, "bad frame on line %d\n", nLine);
			fclose(fp);
			return false;
		}
		if (bHasClock && !ParseTick(apszFields[4], nTick)) {
			fprintf(stderr, "missing or invalid CPU clock on line %d\n", nLine);
			fclose(fp);
			return false;
		}
		int nAddress = 0;
		int nData = 0;
		if (!ParseHexByte(apszFields[2], nAddress) || !ParseHexByte(apszFields[3], nData)) {
			fprintf(stderr, "bad byte value on line %d\n", nLine);
			fclose(fp);
			return false;
		}
		SEvent ev;
		ev.nTick = nTick;
		ev.chEvent = apszFields[1][0];
		ev.nAddress = nAddress;
		ev.nData = nData;
		if (apszFields[1][1] != '\0' ||
			(ev.chEvent != 'A' && ev.chEvent != 'D' && ev.chEvent != 'E' && ev.chEvent != 'W'))
		{
			fprintf(stderr, "bad event type on line %d\n", nLine);
			fclose(fp);
			return false;
		}
		events.push_back(ev);
	}
	const bool bReadError = ferror(fp) != 0;
	fclose(fp);
	if (bReadError) {
		fprintf(stderr, "failed to read log: %s\n", pszPath);
		return false;
	}
	// Writes with the same timestamp still depend on their original bus order.
	std::stable_sort(events.begin(), events.end(),
		[](const SEvent& a, const SEvent& b) {
			return a.nTick < b.nTick;
		});
	return true;
}

static void WriteLE16(FILE* fp, uint16_t v) {
	fputc(v & 0xFF, fp);
	fputc((v >> 8) & 0xFF, fp);
}

static void WriteLE32(FILE* fp, uint32_t v) {
	fputc(v & 0xFF, fp);
	fputc((v >> 8) & 0xFF, fp);
	fputc((v >> 16) & 0xFF, fp);
	fputc((v >> 24) & 0xFF, fp);
}

static bool WriteWav(const char* pszPath, const std::vector<int16_t>& samples,
	int nSampleRate)
{
	FILE* fp = fopen(pszPath, "wb");
	if (fp == NULL) {
		fprintf(stderr, "failed to open wav: %s\n", pszPath);
		return false;
	}
	uint32_t nDataBytes = (uint32_t)(samples.size() * sizeof(int16_t));
	fwrite("RIFF", 1, 4, fp);
	WriteLE32(fp, kRiffOverheadBytes + nDataBytes);
	fwrite("WAVE", 1, 4, fp);
	fwrite("fmt ", 1, 4, fp);
	WriteLE32(fp, 16);
	WriteLE16(fp, 1);                 // PCM
	WriteLE16(fp, kWavChannels);
	WriteLE32(fp, (uint32_t)nSampleRate);
	WriteLE32(fp, (uint32_t)nSampleRate * kWavFrameBytes);
	WriteLE16(fp, kWavFrameBytes);
	WriteLE16(fp, sizeof(int16_t) * CHAR_BIT);
	fwrite("data", 1, 4, fp);
	WriteLE32(fp, nDataBytes);
	if (!samples.empty()) {
		fwrite(&samples[0], sizeof(int16_t), samples.size(), fp);
	}
	const bool bWriteError = ferror(fp) != 0;
	const bool bCloseError = fclose(fp) != 0;
	if (bWriteError || bCloseError) {
		fprintf(stderr, "failed to write wav: %s\n", pszPath);
		return false;
	}
	return true;
}

static void PrintUsage(const char* pszArg0) {
	fprintf(stderr,
		"usage: %s <log.csv> <out.wav> [options]\n"
		"options:\n"
		"  --rate N             output sample rate (default 44100)\n"
		"  --log-rate N         source rate for legacy logs without a header\n"
		"  --base-clock-mhz N   PC-8801 CPU clock MHz (from log, otherwise 4)\n"
		"  --opn               replay lower-port writes as YM2203\n"
		"  --rhythm-dir DIR    load optional 2608_*.WAV samples from DIR\n"
		"  --tail-sec N         render N seconds after last event (default 2)\n"
		"  --fm-only            mute SSG\n"
		"  --ssg-only           mute FM\n"
		"  --fm-ch N            solo FM channel 1..6 (1..3 with --opn)\n"
		"  --ssg-ch N           solo SSG channel 1..3\n",
		pszArg0);
}

int main(int argc, char** argv) {
	if (argc < 3) {
		PrintUsage(argv[0]);
		return 2;
	}
	// This tool replays logs through CPC88Opna::WriteData(); disable the
	// runtime logger so an inherited X88_OPN_LOG does not truncate or
	// overwrite the source log while rendering.
#ifdef _WIN32
	_putenv("X88_OPN_LOG=");
#else
	unsetenv("X88_OPN_LOG");
#endif
	const char* pszLog = argv[1];
	const char* pszWav = argv[2];
	int nSampleRate = 44100;
	int nLegacyLogRate = 0;
	int nBaseClockMhz = 0;
	bool bBaseClockSpecified = false;
	int nTailSec = 2;
	int nSoloFm = -1;
	int nSoloSsg = -1;
	bool bFmOnly = false;
	bool bSsgOnly = false;
	bool bOpn = false;

	for (int n = 3; n < argc; n++) {
		if ((strcmp(argv[n], "--rate") == 0) && (n + 1 < argc)) {
			nSampleRate = atoi(argv[++n]);
		} else if ((strcmp(argv[n], "--log-rate") == 0) && (n + 1 < argc)) {
			nLegacyLogRate = atoi(argv[++n]);
			if (nLegacyLogRate <= 0) {
				fprintf(stderr, "invalid log sample rate\n");
				return 2;
			}
		} else if ((strcmp(argv[n], "--base-clock-mhz") == 0) && (n + 1 < argc)) {
			nBaseClockMhz = atoi(argv[++n]);
			bBaseClockSpecified = true;
		} else if ((strcmp(argv[n], "--tail-sec") == 0) && (n + 1 < argc)) {
			nTailSec = atoi(argv[++n]);
		} else if (strcmp(argv[n], "--fm-only") == 0) {
			bFmOnly = true;
		} else if (strcmp(argv[n], "--ssg-only") == 0) {
			bSsgOnly = true;
		} else if (strcmp(argv[n], "--opn") == 0) {
			bOpn = true;
		} else if ((strcmp(argv[n], "--rhythm-dir") == 0) && (n + 1 < argc)) {
			g_rhythmDir = argv[++n];
		} else if ((strcmp(argv[n], "--fm-ch") == 0) && (n + 1 < argc)) {
			nSoloFm = atoi(argv[++n]);
			if (nSoloFm <= 0) {
				fprintf(stderr, "invalid FM channel\n");
				return 2;
			}
		} else if ((strcmp(argv[n], "--ssg-ch") == 0) && (n + 1 < argc)) {
			nSoloSsg = atoi(argv[++n]) - 1;
		} else {
			PrintUsage(argv[0]);
			return 2;
		}
	}
	if (nSampleRate <= 0) nSampleRate = 44100;
	if (nTailSec < 0) nTailSec = 0;

	std::vector<SEvent> events;
	int nLogRate = nLegacyLogRate > 0? nLegacyLogRate: nSampleRate;
	int nLoggedCpuMhz = 0;
	if (!LoadLog(pszLog, events, nLogRate, nLoggedCpuMhz)) {
		return 1;
	}
	if (!bBaseClockSpecified) {
		nBaseClockMhz = nLoggedCpuMhz != 0? nLoggedCpuMhz: 4;
	} else if (nLoggedCpuMhz != 0 && nBaseClockMhz != nLoggedCpuMhz) {
		fprintf(stderr, "CPU clock option conflicts with the log header\n");
		return 2;
	}
	if (nBaseClockMhz < 4 || nBaseClockMhz > 8) {
		fprintf(stderr, "PC-8801 CPU clock must be between 4 and 8 MHz\n");
		return 2;
	}
	const long long nCpuHz = nBaseClockMhz * 1000000LL;
	const int nSourceRate = nLoggedCpuMhz != 0? (int)nCpuHz: nLogRate;
	const long long nLastTick = events.empty()? 0: events.back().nTick;
	const long long nMaxWavFrames =
		(std::numeric_limits<uint32_t>::max() - kRiffOverheadBytes) / kWavFrameBytes;
	const long long nTailFrames = (long long)nTailSec * nSampleRate;
	if (nLastTick > std::numeric_limits<long long>::max() /
			std::max(nCpuHz, (long long)nSampleRate) ||
		nLastTick * nSampleRate / nSourceRate > nMaxWavFrames - nTailFrames)
	{
		fprintf(stderr, "log is too long for a PCM WAV file\n");
		return 1;
	}
	const auto CeilClock = [nCpuHz](long long nFrame, int nRate) {
		const long long nRemainder = nFrame % nRate * nCpuHz;
		return nFrame / nRate * nCpuHz + (nRemainder + nRate - 1) / nRate;
	};

	CPC88Opna::Initialize();
	CPC88Opna::SetSoundBoardMode(bOpn? CPC88Opna::SOUNDBOARD_OPN: CPC88Opna::SOUNDBOARD_OPNA);
	CPC88Opna::SetBaseClock(nBaseClockMhz);
	CPC88Opna::SetSampleRate(nSampleRate);
	CPC88Opna::SetSampleOutputCallback(OnSamples);
	if (!g_rhythmDir.empty()) {
		CPC88Opna::SetSystemFileOpenCallback(OpenRhythmSample);
	}
	CPC88Opna::Reset();

	if (bFmOnly) CPC88Opna::SetSsgMute(true);
	if (bSsgOnly) CPC88Opna::SetFmMute(true);
	if (nSoloFm > 0) {
		int nChannelBase = bOpn? CPC88Opna::INTERNAL_FM_CHANNEL_BASE:
			CPC88Opna::EXPANSION_FM_CHANNEL_BASE;
		int nChannelCount = bOpn? CPC88Opna::OPN_FM_CHANNEL_COUNT:
			CPC88Opna::OPNA_FM_CHANNEL_COUNT;
		if (nSoloFm > nChannelCount) {
			fprintf(stderr, "FM channel must be 1..%d\n", nChannelCount);
			return 2;
		}
		for (int c = 0; c < CPC88Opna::FM_CHANNEL_COUNT; c++) {
			CPC88Opna::SetFmChMute(c, c != nChannelBase + nSoloFm - 1);
		}
	}
	if ((nSoloSsg >= 0) && (nSoloSsg < CPC88Opna::SSG_CHANNEL_COUNT)) {
		for (int c = 0; c < CPC88Opna::SSG_CHANNEL_COUNT; c++) {
			CPC88Opna::SetSsgChMute(c, c != nSoloSsg);
		}
	}

	long long nCurrentFrame = 0;
	long long nCurrentFmFrame = 0;
	long long nCurrentClock = 0;
	const auto AdvanceToClock = [&](long long nTargetClock) {
		if (nTargetClock > nCurrentClock) {
			CPC88Opna::AdvanceClock((int)(nTargetClock - nCurrentClock));
			nCurrentClock = nTargetClock;
		}
	};
	const int nFmRate = CPC88Opna::FM_SYNTH_RATE;
	const auto AdvanceThrough = [&](long long nFrame, int nRate) {
		const long long nTargetFmFrame = nFrame * nFmRate / nRate;
		while (nCurrentFmFrame < nTargetFmFrame) {
			AdvanceToClock(CeilClock(++nCurrentFmFrame, nFmRate));
			CPC88Opna::AdvanceFmSynthesis();
		}
		AdvanceToClock(CeilClock(nFrame, nRate));
	};
	const auto RenderThrough = [&](long long nTargetFrame) {
		while (nCurrentFrame < nTargetFrame) {
			AdvanceThrough(++nCurrentFrame, nSampleRate);
			CPC88Opna::GenerateWithClockedFm(1);
		}
	};
	for (size_t i = 0; i < events.size(); i++) {
		const SEvent& ev = events[i];
		RenderThrough(ev.nTick * nSampleRate / nSourceRate);
		AdvanceThrough(ev.nTick, nSourceRate);
		if (ev.chEvent == 'A') {
			CPC88Opna::WriteAddress((uint8_t)ev.nAddress);
		} else if (ev.chEvent == 'E') {
			CPC88Opna::WriteAddressUpper((uint8_t)ev.nAddress);
			CPC88Opna::WriteDataUpper((uint8_t)ev.nData);
		} else if (ev.chEvent == 'D') {
			CPC88Opna::WriteAddress((uint8_t)ev.nAddress);
			CPC88Opna::WriteData((uint8_t)ev.nData);
		}
	}
	RenderThrough(nCurrentFrame + nTailFrames);

	if (!WriteWav(pszWav, g_samples, nSampleRate)) {
		return 1;
	}
	fprintf(stderr, "wrote %s (%lld frames, %zu events)\n",
		pszWav, (long long)(g_samples.size() / kWavChannels), events.size());
	return 0;
}
