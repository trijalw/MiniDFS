#ifndef PORTABLE_THREADS_H
#define PORTABLE_THREADS_H

#ifdef _WIN32
    #include <windows.h>
#else
    #include <pthread.h>
    #include <unistd.h>
#endif

#include <cstdint>

// Portable Mutex
class PortableMutex {
public:
    PortableMutex() {
#ifdef _WIN32
        InitializeCriticalSection(&m_cs);
#else
        pthread_mutex_init(&m_mutex, nullptr);
#endif
    }

    ~PortableMutex() {
#ifdef _WIN32
        DeleteCriticalSection(&m_cs);
#else
        pthread_mutex_destroy(&m_mutex);
#endif
    }

    void lock() {
#ifdef _WIN32
        EnterCriticalSection(&m_cs);
#else
        pthread_mutex_lock(&m_mutex);
#endif
    }

    void unlock() {
#ifdef _WIN32
        LeaveCriticalSection(&m_cs);
#else
        pthread_mutex_unlock(&m_mutex);
#endif
    }

private:
#ifdef _WIN32
    CRITICAL_SECTION m_cs;
#else
    pthread_mutex_t m_mutex;
#endif
};

// Portable LockGuard
class PortableLockGuard {
public:
    explicit PortableLockGuard(PortableMutex& mutex) : m_mutex(mutex) {
        m_mutex.lock();
    }
    ~PortableLockGuard() {
        m_mutex.unlock();
    }
private:
    PortableLockGuard(const PortableLockGuard&) = delete;
    PortableLockGuard& operator=(const PortableLockGuard&) = delete;

    PortableMutex& m_mutex;
};

// Sleep helper
inline void portable_sleep(uint32_t seconds) {
#ifdef _WIN32
    Sleep(seconds * 1000);
#else
    sleep(seconds);
#endif
}

// Thread ID helper
inline uint64_t portable_get_thread_id() {
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return reinterpret_cast<uint64_t>(pthread_self());
#endif
}

// Struct to pass arguments to thread helper functions
struct ThreadArgs {
    void (*func)(void*);
    void* arg;
};

#ifdef _WIN32
inline DWORD WINAPI win32_thread_helper(LPVOID param) {
    ThreadArgs* args = reinterpret_cast<ThreadArgs*>(param);
    args->func(args->arg);
    delete args;
    return 0;
}
#else
inline void* posix_thread_helper(void* param) {
    ThreadArgs* args = reinterpret_cast<ThreadArgs*>(param);
    args->func(args->arg);
    delete args;
    return nullptr;
}
#endif

// Portable Thread Spawner
class PortableThread {
public:
    PortableThread() {
#ifdef _WIN32
        m_handle = NULL;
#else
        m_thread = 0;
#endif
    }

    ~PortableThread() {
#ifdef _WIN32
        if (m_handle != NULL) {
            CloseHandle(m_handle);
        }
#endif
    }

    // Prevent copying
    PortableThread(const PortableThread&) = delete;
    PortableThread& operator=(const PortableThread&) = delete;

    bool start(void (*func)(void*), void* arg) {
        ThreadArgs* args = new ThreadArgs{func, arg};
#ifdef _WIN32
        m_handle = CreateThread(NULL, 0, win32_thread_helper, args, 0, NULL);
        if (!m_handle) {
            delete args;
            return false;
        }
        return true;
#else
        int res = pthread_create(&m_thread, nullptr, posix_thread_helper, args);
        if (res != 0) {
            delete args;
            return false;
        }
        return true;
#endif
    }

    void join() {
#ifdef _WIN32
        if (m_handle != NULL) {
            WaitForSingleObject(m_handle, INFINITE);
            CloseHandle(m_handle);
            m_handle = NULL;
        }
#else
        if (m_thread != 0) {
            pthread_join(m_thread, nullptr);
            m_thread = 0;
        }
#endif
    }

    void detach() {
#ifdef _WIN32
        if (m_handle != NULL) {
            CloseHandle(m_handle);
            m_handle = NULL;
        }
#else
        if (m_thread != 0) {
            pthread_detach(m_thread);
            m_thread = 0;
        }
#endif
    }

    bool joinable() const {
#ifdef _WIN32
        return m_handle != NULL;
#else
        return m_thread != 0;
#endif
    }

private:
#ifdef _WIN32
    HANDLE m_handle;
#else
    pthread_t m_thread;
#endif
};

#endif // PORTABLE_THREADS_H
