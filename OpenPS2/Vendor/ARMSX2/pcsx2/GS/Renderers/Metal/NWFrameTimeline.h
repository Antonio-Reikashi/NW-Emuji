// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

class NWFrameTimeline {
public:
	struct Image {
		double display = 0;
		double content = 0;
		float phase = 1;
		uint64_t frame = 0;
	};
	struct Arrival {
		uint64_t frame = 0;
		bool restart = false;
	};

	static constexpr double kStall = 0.125;
	static constexpr double kSnap = 0.0025;

	double quantile = 0.8, steady = 0.004, keep = 2;

	void Reset() {
		const double q = quantile, s = steady, k = keep;
		*this = NWFrameTimeline(m_period);
		quantile = q;
		steady = s;
		keep = k;
	}
	explicit NWFrameTimeline(double period = 1.0 / 30.0) : m_period(period) {}

	double Period() const { return m_period; }
	void SetPeriod(double period) {
		if (std::abs(period - m_period) < 1e-6)
			return;
		m_period = period;
		m_paced = false;
		m_calm = 0;
	}

	bool Paced() const { return m_paced; }
	double Delay() const { return m_delay; }
	double Interval() const { return m_interval; }

	Arrival Arrive(double now) {
		const double gap = m_frame ? now - m_arrival : 0;
		Arrival result{++m_frame, false};
		m_arrival = now;
		m_previous = m_stamp;
		if (!(gap > 0) || gap > std::clamp(2.2 * m_interval, kStall, 2 * kStall)) {
			result.restart = true;
			m_stamp = m_previous = now;
			return result;
		}
		const double before = m_gaps ? m_gap[(m_gaps - 1) % kHistory] : gap;
		m_interval = m_interval > 0 ? m_interval + (gap - m_interval) * 0.12 : gap;
		double stamp = 0;
		switch (m_motion.Best()) {
		case Motion::Own:
			stamp = now;
			break;
		case Motion::Before:
			stamp = m_previous + before;
			stamp += (now - stamp) * 0.05;
			break;
		case Motion::Even: {
			const double even = m_previous + m_interval;
			stamp = even + (now - even) * 0.25;
			break;
		}
		}
		m_stamp = std::max(m_previous + 0.001, stamp);
		m_motion.Step(m_frame, gap, before, m_interval);
		m_gap[m_gaps++ % kHistory] = gap;
		m_late[m_lates++ % kHistory] = now - m_previous;
		Engage(gap);
		return result;
	}

	void NoteChange(uint64_t number, double change) { m_motion.Note(number, change); }
	int Steps() const { return int(m_motion.Best()); }

	template <class Make>
	void Plan(double now, double grid, double lead, Make&& make) {
		if (!m_paced)
			return;
		const double wanted = Wanted(lead);
		const double earliest = grid + std::ceil((now + lead - grid) / m_period - 1e-3) * m_period;
		for (int made = 0; made < kMost; made++) {
			double display = m_shown > 0 ? m_shown + m_period : 0;
			double content;
			if (display <= 0 || std::abs(std::remainder(display - grid, m_period)) > 0.25 * m_period) {
				display = std::max(earliest, m_shown + 0.5 * m_period);
				content = display - wanted;
			} else {
				display = grid + std::round((display - grid) / m_period) * m_period;
				double step = m_period;
				if (display < earliest - 0.25 * m_period) {
					step += std::min(earliest - display, keep * m_period);
					display = earliest;
				}
				const double delay = display - m_content - step;
				const double error = delay - wanted;
				if (std::abs(error) > 2.5 * m_period + 0.01)
					content = display - wanted;
				else
					content = m_content + step + std::clamp(error * m_period / 0.3, -0.12 * m_period, 0.12 * m_period);
			}
			content = std::max(content, m_content);
			if (content > m_stamp + kSnap)
				return;
			m_shown = display;
			m_content = content;
			m_delay = display - content;
			Image image;
			image.display = display;
			image.frame = m_frame;
			const double step = m_stamp - m_previous;
			content = std::clamp(content, m_previous, m_stamp);
			image.phase = step > 0 ? float((content - m_previous) / step) : 1.0f;
			if (content - m_previous < kSnap)
				image.phase = 0;
			if (m_stamp - content < kSnap)
				image.phase = 1;
			image.content = content;
			const uint64_t real = image.phase >= 1 ? image.frame : image.phase <= 0 ? image.frame - 1 : 0;
			if (real && real == m_real)
				continue;
			m_real = real;
			make(image);
		}
	}

private:
	class Motion {
	public:
		enum Kind { Even, Own, Before };

		Kind Best() const { return m_best; }

		void Step(uint64_t number, double own, double before, double even) {
			Entry &e = m_entries[number % m_entries.size()];
			e = {number, {even, own, before}};
		}

		void Note(uint64_t number, double change) {
			const Entry &e = m_entries[number % m_entries.size()];
			if (e.number != number || !(change > 0) || !(e.step[Own] > 0)) {
				m_last = 0;
				return;
			}
			const bool follows = m_last && number == m_last + 1;
			m_last = number;
			std::array<double, 3> speed;
			for (int i = 0; i < 3; i++)
				speed[i] = std::log(change / e.step[i]);
			const double spread = std::abs(std::log(e.step[Own] / e.step[Before])) + std::abs(std::log(e.step[Own] / e.step[Even]));
			if (follows && std::abs(speed[Even] - m_speed[Even]) < 1.5 && spread + m_spread > 0.15) {
				for (int i = 0; i < 3; i++)
					m_rough[i] += (std::abs(speed[i] - m_speed[i]) - m_rough[i]) * 0.04;
				m_seen++;
			}
			m_speed = speed;
			m_spread = spread;
			if (m_seen < 24)
				return;
			const Kind smoothest = m_rough[Own] < m_rough[Before] ? Own : Before;
			if (m_rough[smoothest] < 0.7 * m_rough[Even])
				m_best = smoothest;
			else if (m_best != Even && m_rough[m_best] > 0.85 * m_rough[Even])
				m_best = Even;
		}

	private:
		struct Entry {
			uint64_t number = 0;
			std::array<double, 3> step{};
		};
		std::array<Entry, 16> m_entries{};
		std::array<double, 3> m_speed{}, m_rough{};
		double m_spread = 0;
		uint64_t m_last = 0;
		int m_seen = 0;
		Kind m_best = Even;
	};

	static constexpr int kHistory = 40;
	static constexpr int kMost = 8;

	void Engage(double gap) {
		const int n = std::min(m_gaps, 24);
		if (n < 8)
			return;
		std::array<double, 24> recent;
		double sum = 0;
		for (int i = 0; i < n; i++)
			sum += recent[i] = m_gap[(m_gaps - 1 - i) % kHistory];
		std::sort(recent.begin(), recent.begin() + n);
		const double mean = sum / n;
		const bool slow = mean > 1.12 * m_period || recent[n * 3 / 4] > 1.3 * m_period;
		if (!m_paced && slow) {
			m_paced = true;
			m_shown = m_content = 0;
			m_calm = 0;
		} else if (m_paced) {
			m_calm = gap < 1.2 * m_period && mean < 1.05 * m_period ? m_calm + gap : 0;
			if (m_calm > 2.0)
				m_paced = false;
		}
	}

	double Wanted(double lead) {
		const int n = std::min(m_lates, kHistory);
		std::array<double, kHistory> sorted;
		std::copy_n(m_late.begin(), n, sorted.begin());
		std::sort(sorted.begin(), sorted.begin() + n);
		const double need = (n ? sorted[std::min(n - 1, int(quantile * n))] : 2 * m_period) + lead;
		double worst = 0;
		for (int i = 0; i < std::min(n, 16); i++)
			worst = std::max(worst, std::abs(m_gap[(m_gaps - 1 - i) % kHistory] - m_interval));
		if (n < 16 || worst > steady || m_shown <= 0)
			return need;
		for (int parts = 1; parts <= 3; parts++) {
			const double fit = m_interval / m_period * parts;
			if (std::abs(fit - std::round(fit)) > 0.04 * parts)
				continue;
			const double step = m_period / parts, shortest = sorted[std::min(n - 1, int(0.97 * n))] + lead - step + 0.001;
			const double present = m_shown - m_content, aligned = present + std::remainder(m_content - m_stamp, step);
			if (aligned < shortest) {
				m_spare = 0;
				return aligned + std::ceil((shortest - aligned) / step) * step;
			}
			const double fewer = std::floor((aligned - shortest) / step);
			m_spare = fewer >= 1 ? m_spare + m_interval : 0;
			return m_spare > 3 ? aligned - fewer * step : aligned;
		}
		return need;
	}

	Motion m_motion;
	double m_period;
	uint64_t m_frame = 0, m_real = 0;
	double m_arrival = 0, m_stamp = 0, m_previous = 0, m_interval = 0;
	std::array<double, kHistory> m_gap{}, m_late{};
	int m_gaps = 0, m_lates = 0;
	bool m_paced = false;
	double m_calm = 0, m_spare = 0;
	double m_shown = 0, m_content = 0, m_delay = 0;
};

inline std::atomic<bool> &NWPresentChainEnabled() {
	static std::atomic<bool> enabled{true};
	return enabled;
}

class NWPresentChain {
public:
	struct Plan {
		double first = 0;
		double step = 0;
		bool restart = false;
	};

	void Reset() {
		std::lock_guard<std::mutex> guard(m_lock);
		m_next = 0;
		m_worst = -1;
		m_since = 0;
		m_arrival = m_gap = 0;
	}

	Plan Next(double now, int images, double period) {
		std::lock_guard<std::mutex> guard(m_lock);
		Plan plan;
		plan.step = period;
		images = std::max(images, 1);
		const double gap = m_arrival > 0 ? now - m_arrival : 0;
		m_arrival = now;
		if (gap > 0 && gap < 0.25)
			m_gap = m_gap > 0 ? m_gap + (gap - m_gap) * 0.25 : gap;
		const double ratio = m_gap / period;
		if (!NWPresentChainEnabled().load(std::memory_order_relaxed) || !(ratio > 0.8) || std::abs(ratio - std::round(ratio)) > 0.2) {
			m_next = 0;
			return plan;
		}
		const double earliest = now + m_lead;
		double first = m_next;
		const bool chained = m_next > 0 && std::abs(period - m_period) < 1e-4 && first > earliest - 2.5 * period &&
			first < earliest + 3.0 * period;
		if (!chained) {
			first = Snap(earliest + 0.25 * period, period, true);
			plan.restart = true;
			m_worst = -1;
			m_since = now;
		} else {
			const double late = earliest - first;
			m_worst = std::max(m_worst, late);
			if (late > 0)
				first = Snap(earliest, period, true);
			else
				first = Snap(first, period, false);
			if (now - m_since > 2.0) {
				if (m_worst < -1.3 * period)
					first = Snap(first - period, period, false);
				m_worst = -1;
				m_since = now;
			}
		}
		m_period = period;
		m_next = first + images * period;
		plan.first = first;
		return plan;
	}

	double Target(double display) const {
		std::lock_guard<std::mutex> guard(m_lock);
		return m_phaseKnown ? display - 0.3 * std::min(m_period, 1.0 / 60.0) : display;
	}

	void NoteDisplayed(double planned, double presented) {
		if (!(presented > 0))
			return;
		std::lock_guard<std::mutex> guard(m_lock);
		const double p = m_period;
		if (!m_phaseKnown) {
			m_phase = presented;
			m_phaseKnown = true;
		} else {
			const double offset = std::remainder(presented - m_phase, p);
			if (std::abs(offset) < 0.0015)
				m_phase += offset * 0.1;
			else if (++m_misses > 30) {
				m_phase = presented;
				m_misses = 0;
			}
			if (std::abs(offset) < 0.0015)
				m_misses = 0;
		}
		if (!(planned > 0))
			return;
		if (presented > planned + 0.5 * std::min(p, 1.0 / 60.0)) {
			m_lead = std::min(m_lead + 0.002, 2.0 * p);
			m_onTime = 0;
		} else if (++m_onTime > 240) {
			m_lead = std::max(m_lead - 0.0005, kLead);
			m_onTime = 0;
		}
	}

	double Lead() const {
		std::lock_guard<std::mutex> guard(m_lock);
		return m_lead;
	}

private:
	static constexpr double kLead = 0.006;

	double Snap(double t, double period, bool up) const {
		if (!m_phaseKnown)
			return t;
		const double k = (t - m_phase) / period;
		return m_phase + (up ? std::ceil(k - 0.15) : std::round(k)) * period;
	}

	mutable std::mutex m_lock;
	double m_next = 0, m_period = 1.0 / 60.0, m_arrival = 0, m_gap = 0;
	double m_lead = 0.010, m_worst = -1, m_since = 0;
	double m_phase = 0;
	int m_onTime = 0, m_misses = 0;
	bool m_phaseKnown = false;
};
