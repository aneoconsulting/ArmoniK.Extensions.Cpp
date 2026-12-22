#pragma once

#include <stdexcept>
#include <string>

#include <armonik/common/utils/string_view.h>

namespace ArmoniK {
namespace Sdk {
namespace Client {

/**
 * @brief Task result handler interface class
 *
 * The callbacks run on the SDK thread pool, from inside SessionService::WaitResults().
 *
 * A callback may chain a new SessionService::Submit() on the same session. A WaitResults() called
 * without task ids also waits for the results of these chained tasks; one called with task ids does not.
 * Two constraints apply:
 * - Do not call SessionService::WaitResults() from a callback, on this session or any other: it throws.
 *   The nested call could wait for resources (e.g. GrpcClient__DownloadByteBudget) that its calling
 *   callback holds until it returns, and the number of SDK threads would have no bound.
 * - Do not hold a lock across a SessionService::Submit() call made outside this session's callbacks (from
 *   the main thread, another thread, or a callback of another session) if callbacks take the same lock.
 *   Once GrpcClient__ThreadPoolSize callbacks wait on that lock, they hold every pool thread, the
 *   Submit() cannot upload its tasks, and the pool deadlocks. A callback of this session may hold such a
 *   lock across Submit(): it gives up its pool thread while Submit() waits.
 */
class IServiceInvocationHandler {
public:
  /**
   * @brief Callback function called when a task succeeds.
   * @param result_payload Task result
   * @param taskId Task Id
   * @param result_id Blob ID of the result in ArmoniK storage; pass to BlobDefinition::FromBlobId
   *        to use this result as an input for a subsequent task without re-uploading.
   * @note  Called concurrently for multiple tasks; implementation must be thread-safe.
   */
  virtual void HandleResponse(std::string &&result_payload, armonik::api::string_view taskId,
                              armonik::api::string_view result_id) = 0;

  /**
   * @brief Callback function called when a tasks fails
   * @param e Risen error
   * @param taskId Task Id
   * @note  It can be called for multiple tasks in parallel, so it must be thread-safe
   */
  virtual void HandleError(const std::exception &e, armonik::api::string_view taskId) = 0;
};
} // namespace Client
} // namespace Sdk
} // namespace ArmoniK
