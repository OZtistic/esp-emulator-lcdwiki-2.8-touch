#pragma once

// Adaptive render polling state for EmuControlClient.
// Poll fast for a short burst after a frame change or touch input, then idle.
class RenderPoll {
public:
    static constexpr int IdleMs = 15;
    static constexpr int FastMs = 5;
    static constexpr int FastPolls = 40;

    void reset() { m_fastPollsRemaining = 0; }
    void startBurst() { m_fastPollsRemaining = FastPolls; }

    // A changed frame is followed by the next render request at once.
    int onFrameChanged() {
        startBurst();
        return 0;
    }

    // Return the delay before the next render poll after an unchanged reply.
    int onNoChange() {
        if (m_fastPollsRemaining > 0) {
            --m_fastPollsRemaining;
            return FastMs;
        }
        return IdleMs;
    }

    int fastPollsRemaining() const { return m_fastPollsRemaining; }

private:
    int m_fastPollsRemaining = 0;
};
