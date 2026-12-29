// The mutex and condition variable the worker threads wait on. On the Vita the kernel library's own
// lightweight ones: the C++ library's (pthread-embedded) lost a wake-up now and then.
#pragma once
#include <condition_variable>
#include <mutex>
#ifdef __vita__
#include <atomic>
#include <psp2/kernel/threadmgr.h>

class m1_mutex
{
public:
	m1_mutex() { sceKernelCreateLwMutex(&work, "m1", 0, 0, nullptr); }
	~m1_mutex() { sceKernelDeleteLwMutex(&work); }
	m1_mutex(const m1_mutex &) = delete;
	m1_mutex &operator=(const m1_mutex &) = delete;
	void lock() { sceKernelLockLwMutex(&work, 1, nullptr); }
	void unlock() { sceKernelUnlockLwMutex(&work, 1); }
	SceKernelLwMutexWork work __attribute__((aligned(8)));
};

// Always used with the same mutex, and the state it waits for changes with that mutex held.
class m1_condvar
{
public:
	m1_condvar() = default;
	~m1_condvar() { if (m_made) sceKernelDeleteLwCond(&m_work); }
	m1_condvar(const m1_condvar &) = delete;
	m1_condvar &operator=(const m1_condvar &) = delete;
	template <class P> void wait(std::unique_lock<m1_mutex> &l, P ready)
	{
		while (!ready()) {
			if (!m_made) {                 // (with the mutex held)
				sceKernelCreateLwCond(&m_work, "m1", 0, &l.mutex()->work, nullptr);
				m_made = true;
			}
			sceKernelWaitLwCond(&m_work, nullptr);
		}
	}
	// not made yet: nobody has waited, and whoever is about to will see the new state first
	void notify_one() { if (m_made) sceKernelSignalLwCond(&m_work); }
	void notify_all() { if (m_made) sceKernelSignalLwCondAll(&m_work); }
private:
	SceKernelLwCondWork m_work __attribute__((aligned(8)));
	std::atomic<bool> m_made{false};
};
#else
using m1_mutex = std::mutex;
using m1_condvar = std::condition_variable;
#endif
