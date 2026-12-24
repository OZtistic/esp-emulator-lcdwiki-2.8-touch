#pragma once

#include <QtGlobal>

#include "WavHeader.hpp"

// Tracks the live-audio sample rate. It uses a valid codec play rate when one
// is reported, and keeps the current rate otherwise.
class LiveAudioRate {
public:
    explicit LiveAudioRate(int fallback = 16000) { reset(fallback); }

    void reset(int fallback = 16000) {
        m_rate = isValidWavSampleRate(fallback) ? fallback : 16000;
        m_reported = false;
    }

    int rate() const { return m_rate; }

    bool hasReport() const { return m_reported; }

    bool updateFromCodec(int playHz) {
        if (!isValidWavSampleRate(playHz)) {
            return false;
        }
        m_reported = true;
        if (m_rate == playHz) {
            return false;
        }
        m_rate = playHz;
        return true;
    }

private:
    int m_rate = 16000;
    bool m_reported = false;
};
