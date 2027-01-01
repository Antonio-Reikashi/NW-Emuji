#pragma once

class ReadbackStallDetector {
public:
	static constexpr int WINDOW_FRAMES = 120;
	static constexpr int MIN_FRAMES_WITH_READBACK = 108;
	static constexpr double MIN_WAIT_SECONDS = 0.030;

	bool EndFrame(int blockingReadbacks, double waitSeconds) {
		if (triggered_) {
			return false;
		}
		frames_++;
		if (blockingReadbacks > 0) {
			framesWithReadback_++;
		}
		waitSeconds_ += waitSeconds;
		if (frames_ < WINDOW_FRAMES) {
			return false;
		}
		const bool stalls = framesWithReadback_ >= MIN_FRAMES_WITH_READBACK && waitSeconds_ >= MIN_WAIT_SECONDS;
		lastFramesWithReadback_ = framesWithReadback_;
		lastWaitSeconds_ = waitSeconds_;
		frames_ = 0;
		framesWithReadback_ = 0;
		waitSeconds_ = 0.0;
		triggered_ = stalls;
		return stalls;
	}

	bool Triggered() const { return triggered_; }
	int LastFramesWithReadback() const { return lastFramesWithReadback_; }
	double LastWaitSeconds() const { return lastWaitSeconds_; }

	void Reset() {
		*this = ReadbackStallDetector();
	}

private:
	int frames_ = 0;
	int framesWithReadback_ = 0;
	double waitSeconds_ = 0.0;
	int lastFramesWithReadback_ = 0;
	double lastWaitSeconds_ = 0.0;
	bool triggered_ = false;
};
