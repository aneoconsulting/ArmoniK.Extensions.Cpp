#include "armonik/sdk/common/TaskOptions.h"

#include <armonik/common/objects.pb.h>

using namespace ArmoniK::Sdk::Common;

TaskOptions::operator armonik::api::grpc::v1::TaskOptions() const {
  armonik::api::grpc::v1::TaskOptions raw;
  raw.mutable_max_duration()->set_seconds(max_duration.seconds);
  raw.mutable_max_duration()->set_nanos(max_duration.nanos);
  raw.set_application_name(application_name);
  raw.set_application_namespace(application_namespace);
  raw.set_application_service(application_service);
  raw.set_application_version(application_version);
  raw.set_partition_id(partition_id);
  raw.set_engine_type(engine_type);
  raw.set_priority(priority);
  raw.set_max_retries(max_retries);
  raw.mutable_options()->insert(options.begin(), options.end());

  return raw;
}

TaskOptions::TaskOptions(const armonik::api::grpc::v1::TaskOptions &raw)
    : application_name(raw.application_name()), application_version(raw.application_version()),
      application_namespace(raw.application_namespace()), application_service(raw.application_service()),
      partition_id(raw.partition_id()), engine_type(raw.engine_type()), priority(raw.priority()),
      max_retries(raw.max_retries()), max_duration{raw.max_duration().seconds(), raw.max_duration().nanos()},
      options(raw.options().begin(), raw.options().end()) {}
