#pragma once

#include <armonik/worker/utils/WorkerServer.h>
#include <atomic>
#include <cerrno>
#include <semaphore.h>
#include <signal.h>
#include <thread>

namespace ArmoniK {
namespace Sdk {
namespace Worker {

namespace internal {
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

inline void OnTerminationSignal(int) { sem_post(&TerminationSemaphore()); }
} // namespace internal

/**
 * @brief Runs the worker server until the process receives SIGTERM or SIGINT, then shuts it down.
 *
 * Use it in place of WorkerServer::run:
 * @code
 * auto server = armonik::api::worker::WorkerServer::create<MyWorker>(config);
 * ArmoniK::Sdk::Worker::RunUntilTerminated(*server);
 * @endcode
 * On SIGTERM or SIGINT, in-flight tasks complete, then the function returns. The worker is destroyed with the
 * WorkerServer, so destructors run (for example ConventionExecutor's, which leaves the current session).
 * The signal handlers are installed for the duration of the call and the previous ones are restored on return.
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
    explicit TerminationWatcher(armonik::api::worker::WorkerServer &server)
        : semaphore(internal::TerminationSemaphore()) {
      struct sigaction action{};
      action.sa_handler = &internal::OnTerminationSignal;
      sigemptyset(&action.sa_mask);
      sigaction(SIGTERM, &action, &previous_term);
      sigaction(SIGINT, &action, &previous_int);
      watcher = std::thread([this, &server] {
        while (sem_wait(&semaphore) == -1 && errno == EINTR) {
        }
        if (!stopped) {
          server.logger.info("Termination signal received, shutting down the worker server");
          server.shutdown();
        }
      });
    }
    ~TerminationWatcher() {
      stopped = true;
      sem_post(&semaphore);
      watcher.join();
      sigaction(SIGTERM, &previous_term, nullptr);
      sigaction(SIGINT, &previous_int, nullptr);
      while (sem_trywait(&semaphore) == 0) {
      }
    }
    TerminationWatcher(const TerminationWatcher &) = delete;
    TerminationWatcher &operator=(const TerminationWatcher &) = delete;

  private:
    sem_t &semaphore;
    struct sigaction previous_term{};
    struct sigaction previous_int{};
    std::atomic<bool> stopped{false};
    std::thread watcher;
  };

  TerminationWatcher watcher(server);
  server.run();
}

} // namespace Worker
} // namespace Sdk
} // namespace ArmoniK
