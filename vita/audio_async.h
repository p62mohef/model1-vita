// The sound board on a thread (a core) of its own. The main board only talks to it through a serial
// line, so a frame's bytes are noted with the scanline they arrive at, and the worker replays that
// frame while the main board runs the next one. What the sound board answers during frame N is seen
// by the main board from the start of frame N+2: always the same, whatever the timing of the threads.
#pragma once
#include "m1audio.h"
#include "parallel.h"
#include <chrono>
#include <deque>
#include <thread>
#include <vector>

class audio_async
{
public:
	audio_async(m1audio &board, double line_usec) : m_board(board), m_usec(line_usec) {}
	~audio_async()
	{
		{ std::lock_guard<m1_mutex> l(m_mu); m_quit = true; }
		m_cv.notify_all();
		if (m_th.joinable()) m_th.join();
	}
	// main board's side
	void line() { m_cur.push_back(LINE); }
	void rx(uint8_t b) { m_cur.push_back(uint16_t(RX | b)); }
	bool has_reply() const { return !m_ready.empty(); }
	uint8_t reply() { const uint8_t b = m_ready.front(); m_ready.pop_front(); return b; }
	void end_frame(std::vector<int16_t> &out)
	{
		collect(out);
		{
			std::lock_guard<m1_mutex> l(m_mu);
			if (!m_th.joinable()) m_th = std::thread([this] { loop(); });
			m_job.swap(m_cur);
			m_cur.clear();
			m_busy = true;
		}
		m_cv.notify_all();
	}
	// waits for the worker and takes what it made (its samples, its answers)
	void collect(std::vector<int16_t> &out)
	{
		if (m_busy) row_pool::get().help_while(m_busy);        // (drawing meanwhile, if there's something to)
		std::unique_lock<m1_mutex> l(m_mu);
		out.insert(out.end(), m_out.begin(), m_out.end());
		m_out.clear();
		m_ready.insert(m_ready.end(), m_tx.begin(), m_tx.end());
		m_tx.clear();
	}
	void clear() { std::vector<int16_t> none; collect(none); m_ready.clear(); m_cur.clear(); }
	uint64_t take_busy_us() { std::lock_guard<m1_mutex> l(m_mu); const uint64_t v = m_us; m_us = 0; return v; }

private:
	static constexpr uint16_t LINE = 0x100, RX = 0x200;
	m1audio &m_board;
	const double m_usec;
	std::vector<uint16_t> m_cur, m_job;
	std::vector<int16_t> m_out;
	std::vector<uint8_t> m_tx;
	std::deque<uint8_t> m_ready;
	uint64_t m_us = 0;
	std::atomic<bool> m_busy{false};
	bool m_quit = false;
	m1_mutex m_mu;
	m1_condvar m_cv;
	std::thread m_th;

	void loop()
	{
		m1_worker_started(M1_WORKER_AUDIO, 0);
		std::unique_lock<m1_mutex> l(m_mu);
		for (;;) {
			m_cv.wait(l, [&] { return m_quit || m_busy; });
			if (m_quit) return;
			l.unlock();
			const auto t0 = std::chrono::steady_clock::now();
			for (const uint16_t e : m_job) {
				if (e & RX) m_board.rx_byte(uint8_t(e));
				else m_board.run(m_usec, m_out);
			}
			m_board.finish(m_out);
			while (m_board.tx_pending()) m_tx.push_back(m_board.tx_byte());
			const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
			l.lock();
			m_us += uint64_t(us);
			m_busy = false;
			l.unlock();
			row_pool::get().poke();
			l.lock();
		}
	}
};
