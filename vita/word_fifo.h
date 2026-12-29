// The TGP's FIFOs: std::deque's names for what they need of it, in a ring that grows
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
class word_fifo
{
	std::vector<uint32_t> m_words = std::vector<uint32_t>(256);
	size_t m_out = 0, m_in = 0;            // counts, not places
public:
	bool empty() const { return m_in == m_out; }
	size_t size() const { return m_in - m_out; }
	uint32_t front() const { return m_words[m_out & (m_words.size() - 1)]; }
	void pop_front() { m_out++; }
	void clear() { m_out = m_in = 0; }
	void push_back(uint32_t v)
	{
		if (size() == m_words.size()) {
			std::vector<uint32_t> more(m_words.size() * 2);
			const size_t n = size();
			for (size_t i = 0; i < n; i++) more[i] = m_words[(m_out + i) & (m_words.size() - 1)];
			m_words.swap(more);
			m_out = 0; m_in = n;
		}
		m_words[m_in++ & (m_words.size() - 1)] = v;
	}
};
