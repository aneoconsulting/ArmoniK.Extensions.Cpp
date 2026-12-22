#pragma once

#include <armonik/worker/utils/WorkerServer.h>
#include <atomic>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <climits>
#include <windows.h>
#else
#include <cerrno>
#include <semaphore.h>
#include <signal.h>
#endif

namespace ArmoniK {
namespace Sdk {
namespace Worker {

namespace internal {
#ifdef _WIN32
/**
 * @brief Semaphore released by the console control handler.
 */
inline HANDLE TerminationSemaphore() {
  static const HANDLE semaphore = CreateSemaphoreA(nullptr, 0, LONG_MAX, nullptr);
  return semaphore;
}

inline void PostTermination() { ReleaseSemaphore(TerminationSemaphore(), 1, nullptr); }
inline void WaitTermination() { WaitForSingleObject(TerminationSemaphore(), INFINITE); }
inline bool TryWaitTermination() { return WaitForSingleObject(TerminationSemaphore(), 0) == WAIT_OBJECT_0; }

inline BOOL WINAPI OnConsoleEvent(DWORD event) {
  switch (event) {
  case CTRL_C_EVENT:
  case CTRL_BREAK_EVENT:
    PostTermination();
    return TRUE;
  case CTRL_CLOSE_EVENT:
  case CTRL_SHUTDOWN_EVENT:
    // The process ends as soon as the handler returns: block, so that it ends when main returns or when the
    // system timeout expires.
    PostTermination();
    Sleep(INFINITE);
    return TRUE;
  default:
    return FALSE;
  }
}

/**
 * @brief Installs the console control handler, and removes it on destruction.
 */
class TerminationHandlers {
public:
  TerminationHandlers() {
    TerminationSemaphore();
    SetConsoleCtrlHandler(&OnConsoleEvent, TRUE);
  }
  ~TerminationHandlers() {
    SetConsoleCtrlHandler(&OnConsoleEvent, FALSE);
    while (TryWaitTermination()) {
    }
  }
  TerminationHandlers(const TerminationHandlers &) = delete;
  TerminationHandlers &operator=(const TerminationHandlers &) = delete;
};
#else
/**
 * @brief Semaphore posted by the termination signal handler. sem_post is async-signal-safe.
 */
inline sem_t &TerminationSemaphore() {
  struct Semaphore {
    sem_t sem;
    Semaphore() { sem_init(&sem, 0, 0); }
  };
  static Semaphore semaphore;
  return semaphore.sem;
}

inline void PostTermination() { sem_post(&TerminationSemaphore()); }
inline void WaitTermination() {
  while (sem_wait(&TerminationSemaphore()) == -1 && errno == EINTR) {
  }
}
inline bool TryWaitTermination() { return sem_trywait(&TerminationSemaphore()) == 0; }

inline void OnTerminationSignal(int) { PostTermination(); }

/**
 * @brief Installs the SIGTERM and SIGINT handlers, and restores the previous ones on destruction.
 */
class TerminationHandlers {
public:
  TerminationHandlers() {
    // Initializes the semaphore now: a static initialization inside the handler is not async-signal-safe
    TerminationSemaphore();
    struct sigaction action{};
    action.sa_handler = &OnTerminationSignal;
    // The signal may interrupt any thread, including one running a task: restart its blocking system calls
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, &previous_term);
    sigaction(SIGINT, &action, &previous_int);
  }
  ~TerminationHandlers() {
    sigaction(SIGTERM, &previous_term, nullptr);
    sigaction(SIGINT, &previous_int, nullptr);
    while (TryWaitTermination()) {
    }
  }
  TerminationHandlers(const TerminationHandlers &) = delete;
  TerminationHandlers &operator=(const TerminationHandlers &) = delete;

private:
  struct sigaction previous_term{};
  struct sigaction previous_int{};
};
#endif
} // namespace internal

/**
 * @brief Runs the worker server until the process is asked to terminate, then shuts it down.
 *
 * Use it in place of WorkerServer::run:
 * @code
 * auto server = armonik::api::worker::WorkerServer::create<MyWorker>(config);
 * ArmoniK::Sdk::Worker::RunUntilTerminated(*server);
 * @endcode
 * On SIGTERM or SIGINT (on Windows, a console control event: Ctrl+C, Ctrl+Break, close or shutdown), in-flight
 * tasks complete, then the function returns. The worker is destroyed with the WorkerServer, so destructors run
 * (for example ConventionExecutor's, which leaves the current session). The handlers are installed for the
 * duration of the call and the previous ones are restored on return.
 *
 * @param server Worker server to run
 *
 * @note Header-only, like ConventionExecutor.h: including it requires ArmoniK.Api.Worker.
 */
inline void RunUntilTerminated(armonik::api::worker::WorkerServer &server) {
  // Installs the handlers and the watcher thread; on scope exit, normal or by exception, stops the watcher and
  // restores the previous handlers.
  class TerminationWatcher {
  public:
    explicit TerminationWatcher(armonik::api::worker::WorkerServer &server) {
      watcher = std::thread([this, &server] {
        internal::WaitTermination();
        if (!stopped) {
          server.logger.info("Termination signal received, shutting down the worker server");
          server.shutdown();
        }
      });
    }
    ~TerminationWatcher() {
      stopped = true;
      internal::PostTermination();
      watcher.join();
    }
    TerminationWatcher(const TerminationWatcher &) = delete;
    TerminationWatcher &operator=(const TerminationWatcher &) = delete;

  private:
    internal::TerminationHandlers handlers;
    std::atomic<bool> stopped{false};
    std::thread watcher;
  };

  TerminationWatcher watcher(server);
  server.run();
}

} // namespace Worker
} // namespace Sdk
} // namespace ArmoniK
