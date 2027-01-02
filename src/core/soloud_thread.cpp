/*
SoLoud audio engine
Copyright (c) 2013-2015 Jari Komppa

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

#include "soloud_thread.h"

#ifdef _WIN32 // not pthreads for MinGW either, because not all of its variants come with them
#define WIN32_LEAN_AND_MEAN
#include <process.h>
#include <windows.h>
#else
#include <errno.h>
#include <pthread.h>
#include <time.h>
#endif

#ifdef __EMSCRIPTEN__
#include <atomic>
#endif

#include <new>

// std::mutex, std::thread and std::chrono's clocks need the C++ runtime library (see src/nocxx)

namespace SoLoud::Thread
{

#ifdef __EMSCRIPTEN__

// Emscripten's AudioWorklet threads are not pthreads, so
// pthread_mutex_t does not synchronize with them.
// Use an atomic spinlock instead, which compiles to WASM atomic
// instructions that work across all thread types.

using MutexType = std::atomic_flag;

static void initMutex(MutexType * /*aMutex*/) {}

static void deinitMutex(MutexType * /*aMutex*/) {}

void lockMutex(void *aHandle)
{
	auto *flag = static_cast<std::atomic_flag *>(aHandle);
	while (flag->test_and_set(std::memory_order_acquire))
	{
		while (flag->test(std::memory_order_relaxed))
		{
		}
	}
}

void unlockMutex(void *aHandle)
{
	auto *flag = static_cast<std::atomic_flag *>(aHandle);
	flag->clear(std::memory_order_release);
}

#elif defined(_WIN32)

// not an SRWLOCK, which needs at least Windows Vista

using MutexType = CRITICAL_SECTION;

static void initMutex(MutexType *aMutex)
{
	InitializeCriticalSection(aMutex);
}

static void deinitMutex(MutexType *aMutex)
{
	DeleteCriticalSection(aMutex);
}

void lockMutex(void *aHandle)
{
	auto *mutex = static_cast<CRITICAL_SECTION *>(aHandle);
	EnterCriticalSection(mutex);
}

void unlockMutex(void *aHandle)
{
	auto *mutex = static_cast<CRITICAL_SECTION *>(aHandle);
	LeaveCriticalSection(mutex);
}

#else

using MutexType = pthread_mutex_t;

static void initMutex(MutexType *aMutex)
{
	pthread_mutex_init(aMutex, nullptr);
}

static void deinitMutex(MutexType *aMutex)
{
	pthread_mutex_destroy(aMutex);
}

void lockMutex(void *aHandle)
{
	auto *mutex = static_cast<pthread_mutex_t *>(aHandle);
	pthread_mutex_lock(mutex);
}

void unlockMutex(void *aHandle)
{
	auto *mutex = static_cast<pthread_mutex_t *>(aHandle);
	pthread_mutex_unlock(mutex);
}

#endif

void *createMutex()
{
	auto *mutex = new (std::nothrow) MutexType();
	if (mutex)
		initMutex(mutex);
	return mutex;
}

void destroyMutex(void *aHandle)
{
	auto *mutex = static_cast<MutexType *>(aHandle);
	if (mutex)
		deinitMutex(mutex);
	delete mutex;
}

Mutex::Mutex()
{
	static_assert(sizeof(MutexType) <= sizeof(mStorage) && alignof(MutexType) <= alignof(Mutex));
	initMutex(new (mStorage) MutexType());
}

Mutex::~Mutex()
{
	deinitMutex(reinterpret_cast<MutexType *>(mStorage));
}

struct soloud_thread_data
{
	threadFunction mFunc;
	void *mParam;
};

#ifdef _WIN32

struct ThreadHandleData
{
	HANDLE thread;
};

static unsigned int __stdcall threadfunc(void *aData)
{
	auto *d = static_cast<soloud_thread_data *>(aData);
	d->mFunc(d->mParam);
	delete d;
	return 0;
}

ThreadHandle createThread(threadFunction aThreadFunction, void *aParameter)
{
	soloud_thread_data *d = new (std::nothrow) soloud_thread_data{aThreadFunction, aParameter};
	ThreadHandleData *threadHandle = new (std::nothrow) ThreadHandleData{};
	if (d && threadHandle)
		threadHandle->thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, threadfunc, d, 0, nullptr));
	if (!d || !threadHandle || !threadHandle->thread)
	{
		delete threadHandle;
		delete d;
		return nullptr;
	}
	return threadHandle;
}

void sleep(int aMSec)
{
	Sleep(aMSec);
}

void wait(ThreadHandle aThreadHandle)
{
	if (aThreadHandle && aThreadHandle->thread)
	{
		WaitForSingleObject(aThreadHandle->thread, INFINITE);
		CloseHandle(aThreadHandle->thread);
		aThreadHandle->thread = nullptr;
	}
}

int getTimeMillis()
{
	LARGE_INTEGER frequency, now;
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&now);
	const long long seconds = now.QuadPart / frequency.QuadPart;
	const long long remainder = now.QuadPart % frequency.QuadPart;
	return static_cast<int>(seconds * 1000 + remainder * 1000 / frequency.QuadPart);
}

#else

struct ThreadHandleData
{
	pthread_t thread;
	bool joinable;
};

static void *threadfunc(void *aData)
{
	auto *d = static_cast<soloud_thread_data *>(aData);
	d->mFunc(d->mParam);
	delete d;
	return nullptr;
}

ThreadHandle createThread(threadFunction aThreadFunction, void *aParameter)
{
	soloud_thread_data *d = new (std::nothrow) soloud_thread_data{aThreadFunction, aParameter};
	ThreadHandleData *threadHandle = new (std::nothrow) ThreadHandleData{};
	if (!d || !threadHandle || pthread_create(&threadHandle->thread, nullptr, threadfunc, d) != 0)
	{
		delete threadHandle;
		delete d;
		return nullptr;
	}
	threadHandle->joinable = true;
	return threadHandle;
}

void sleep(int aMSec)
{
	timespec remaining{};
	remaining.tv_sec = aMSec / 1000;
	remaining.tv_nsec = (aMSec % 1000) * 1000000L;
	// continue if a signal interrupts it
	while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
	{
	}
}

void wait(ThreadHandle aThreadHandle)
{
	if (aThreadHandle && aThreadHandle->joinable)
	{
		pthread_join(aThreadHandle->thread, nullptr);
		aThreadHandle->joinable = false;
	}
}

int getTimeMillis()
{
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	return static_cast<int>(static_cast<long long>(now.tv_sec) * 1000 + now.tv_nsec / 1000000);
}

#endif

void release(ThreadHandle aThreadHandle)
{
	delete aThreadHandle;
}

static void poolWorker(void *aParam)
{
	Pool *myPool = (Pool *)aParam;
	while (myPool->mRunning)
	{
		PoolTask *t = myPool->getWork();
		if (!t)
		{
			sleep(1);
		}
		else
		{
			t->work();
		}
	}
}

Pool::Pool()
{
	mRunning = 0;
	mThreadCount = 0;
	mThread = nullptr;
	mWorkMutex = nullptr;
	mRobin = 0;
	mMaxTask = 0;
	for (int i = 0; i < MAX_THREADPOOL_TASKS; i++)
		mTaskArray[i] = nullptr;
}

Pool::~Pool()
{
	mRunning = 0;
	int i;
	for (i = 0; i < mThreadCount; i++)
	{
		wait(mThread[i]);
		release(mThread[i]);
	}
	delete[] mThread;
	if (mWorkMutex)
		destroyMutex(mWorkMutex);
}

void Pool::init(int aThreadCount)
{
	if (aThreadCount > 0)
	{
		mMaxTask = 0;
		mWorkMutex = createMutex();
		mThread = new (std::nothrow) ThreadHandle[aThreadCount];
		if (!mWorkMutex || !mThread)
			return;
		mRunning = 1;
		int i;
		for (i = 0; i < aThreadCount; i++)
		{
			ThreadHandle thread = createThread(poolWorker, this);
			if (!thread)
				break;
			mThread[i] = thread;
		}
		mThreadCount = i;
	}
}

void Pool::addWork(PoolTask *aTask)
{
	if (mThreadCount == 0)
	{
		aTask->work();
	}
	else
	{
		lockMutex(mWorkMutex);
		if (mMaxTask == MAX_THREADPOOL_TASKS)
		{
			// If we're at max tasks, do the task on calling thread
			// (we're in trouble anyway, might as well slow down adding more work)
			unlockMutex(mWorkMutex);
			aTask->work();
		}
		else
		{
			mTaskArray[mMaxTask] = aTask;
			mMaxTask++;
			unlockMutex(mWorkMutex);
		}
	}
}

PoolTask *Pool::getWork()
{
	PoolTask *t = nullptr;
	lockMutex(mWorkMutex);
	if (mMaxTask > 0)
	{
		int r = mRobin % mMaxTask;
		mRobin++;
		t = mTaskArray[r];
		mTaskArray[r] = mTaskArray[mMaxTask - 1];
		mMaxTask--;
	}
	unlockMutex(mWorkMutex);
	return t;
}
} // namespace SoLoud::Thread
