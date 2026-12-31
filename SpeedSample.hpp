#ifndef HPP_SPEEDSAMPLE
#define HPP_SPEEDSAMPLE

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>

class SpeedSample {
private:
	using timepoint = std::chrono::time_point<std::chrono::steady_clock>;

public:
	explicit SpeedSample(size_t length);
	~SpeedSample() = default;

	double getSpeed() const;
	double getAverageSpeed() const;
	uint64_t getTotalCount() const noexcept { return m_totalCount; }
	void sample(double V);
	void reset();

private:
	static timepoint now();

	size_t m_length;
	timepoint m_startTime;
	timepoint m_lastTime;
	uint64_t m_totalCount;
	std::deque<double> m_lSpeeds;
};

#endif /* HPP_SPEEDSAMPLE */