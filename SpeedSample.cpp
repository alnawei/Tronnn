#include "SpeedSample.hpp"

SpeedSample::SpeedSample(const size_t length)
	: m_length(length > 0 ? length : 1),
	  m_startTime(now()),
	  m_lastTime(m_startTime),
	  m_totalCount(0) {
}

void SpeedSample::reset() {
	m_startTime = now();
	m_lastTime = m_startTime;
	m_totalCount = 0;
	m_lSpeeds.clear();
}

double SpeedSample::getSpeed() const {
	if (m_lSpeeds.empty()) {
		return 0.0;
	}
	const auto deltaMs = std::chrono::duration_cast<std::chrono::milliseconds>(now() - m_lastTime).count();
	if (deltaMs > 10000) {
		return 0.0;
	}
	double sum = 0.0;
	for (double v : m_lSpeeds) {
		sum += v;
	}
	return sum / static_cast<double>(m_lSpeeds.size());
}

double SpeedSample::getAverageSpeed() const {
	const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now() - m_startTime).count();
	if (elapsedUs <= 0 || m_totalCount == 0) {
		return 0.0;
	}
	return (static_cast<double>(m_totalCount) * 1.0e6) / static_cast<double>(elapsedUs);
}

void SpeedSample::sample(const double V) {
	const timepoint newTime = now();
	const auto deltaUs = std::chrono::duration_cast<std::chrono::microseconds>(newTime - m_lastTime).count();
	m_lastTime = newTime;
	m_totalCount += static_cast<uint64_t>(V);

	if (deltaUs > 0) {
		const double rate = (V * 1.0e6) / static_cast<double>(deltaUs);
		m_lSpeeds.push_back(rate);
		if (m_lSpeeds.size() > m_length) {
			m_lSpeeds.pop_front();
		}
	}
}

SpeedSample::timepoint SpeedSample::now() {
	return std::chrono::steady_clock::now();
}
