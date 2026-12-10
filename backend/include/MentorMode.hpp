#pragma once

// Mentor mode (trainee side)
// -------------------------
// When enabled on the TRAINEE's TrackAudio, any transmission received from a
// configured mentor/examiner callsign on a frequency where the trainee has TX
// enabled immediately closes the trainee's PTT and keeps it blocked until the
// mentor stops transmitting. Pilots then only hear the mentor, no blocked freq.
//
// To transmit again after the mentor finishes, the trainee must release and
// press PTT again (holding PTT through the mentor's call does not resume TX).
//
// Callsign patterns are comma/space separated and support '*' wildcards,
// e.g. "LYBA_M_TWR, *_M_*". Matching is case-insensitive.

#include "Shared.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <plog/Log.h>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

class MentorMode {
public:
    static void Configure(bool enabled, const std::string& patterns)
    {
        std::lock_guard<std::mutex> lock(mtx);
        mEnabled = enabled;
        mPatterns.clear();
        std::string normalized = patterns;
        std::replace(normalized.begin(), normalized.end(), ',', ' ');
        std::replace(normalized.begin(), normalized.end(), ';', ' ');
        std::istringstream iss(normalized);
        std::string token;
        while (iss >> token) {
            mPatterns.push_back(toUpper(token));
        }
        mActiveMentorTx.clear();
        mBlocking = false;
        PLOGI << "Mentor mode " << (enabled ? "enabled" : "disabled") << " with "
              << mPatterns.size() << " callsign pattern(s)";
    }

    // True while a mentor is transmitting on one of our TX frequencies.
    static bool IsBlocking() { return mBlocking.load(); }

    static void OnStationRxBegin(const std::string& callsign, unsigned int frequency)
    {
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (!mEnabled || !mClient || !matches(callsign)) {
                return;
            }
            if (!mClient->GetTxState(frequency)) {
                return; // We are not transmitting on this frequency, nothing to override
            }
            mActiveMentorTx.emplace(frequency, toUpper(callsign));
            mBlocking = true;
        }
        PLOGI << "Mentor override: " << callsign << " transmitting on " << frequency
              << ", closing local PTT";
        mClient->SetPtt(false);
    }

    static void OnStationRxEnd(const std::string& callsign, unsigned int frequency)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (mActiveMentorTx.erase({ frequency, toUpper(callsign) }) > 0
            && mActiveMentorTx.empty()) {
            mBlocking = false;
            PLOGI << "Mentor override released";
        }
    }

    static void Reset()
    {
        std::lock_guard<std::mutex> lock(mtx);
        mActiveMentorTx.clear();
        mBlocking = false;
    }

private:
    static std::string toUpper(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return s;
    }

    // Simple glob match supporting '*' (any sequence) and '?' (single char).
    static bool glob(const std::string& pattern, const std::string& text)
    {
        size_t p = 0, t = 0, star = std::string::npos, mark = 0;
        while (t < text.size()) {
            if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                ++p;
                ++t;
            } else if (p < pattern.size() && pattern[p] == '*') {
                star = p++;
                mark = t;
            } else if (star != std::string::npos) {
                p = star + 1;
                t = ++mark;
            } else {
                return false;
            }
        }
        while (p < pattern.size() && pattern[p] == '*') {
            ++p;
        }
        return p == pattern.size();
    }

    static bool matches(const std::string& callsign)
    {
        const auto upper = toUpper(callsign);
        return std::any_of(mPatterns.begin(), mPatterns.end(),
            [&](const std::string& pattern) { return glob(pattern, upper); });
    }

    inline static std::mutex mtx;
    inline static bool mEnabled = false;
    inline static std::vector<std::string> mPatterns;
    inline static std::set<std::pair<unsigned int, std::string>> mActiveMentorTx;
    inline static std::atomic_bool mBlocking = false;
};
