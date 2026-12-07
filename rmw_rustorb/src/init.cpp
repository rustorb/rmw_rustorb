// Init options and contexts: rmw_init_options_*, rmw_init, rmw_shutdown,
// rmw_context_fini. A context is a DDS participant.

#include <new>

#include "rcutils/allocator.h"
#include "rcutils/strdup.h"
#include "rmw/discovery_options.h"
#include "rmw/domain_id.h"
#include "rmw/init.h"
#include "rmw/init_options.h"
#include "rmw/security_options.h"

#include "common.hpp"

extern "C"
{
rmw_ret_t
rmw_init_options_init(rmw_init_options_t * init_options, rcutils_allocator_t allocator)
{
  RRMW_CHECK_NULL(init_options, RMW_RET_INVALID_ARGUMENT);
  RCUTILS_CHECK_ALLOCATOR(&allocator, return RMW_RET_INVALID_ARGUMENT);
  if (init_options->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected zero-initialized init_options");
    return RMW_RET_INVALID_ARGUMENT;
  }
  // The fields not named here stay as zero-initialized.
  init_options->instance_id = 0;
  init_options->implementation_identifier = rrmw_identifier();
  init_options->allocator = allocator;
  init_options->impl = nullptr;
  init_options->enclave = nullptr;
  init_options->domain_id = RMW_DEFAULT_DOMAIN_ID;
  init_options->security_options = rmw_get_default_security_options();
  init_options->discovery_options = rmw_get_zero_initialized_discovery_options();
  return rmw_discovery_options_init(&init_options->discovery_options, 0, &allocator);
}

rmw_ret_t
rmw_init_options_copy(const rmw_init_options_t * src, rmw_init_options_t * dst)
{
  RRMW_CHECK_NULL(src, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(dst, RMW_RET_INVALID_ARGUMENT);
  if (!src->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected initialized src");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_OURS(src, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (dst->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected zero-initialized dst");
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rcutils_allocator_t * allocator = &src->allocator;
  RCUTILS_CHECK_ALLOCATOR(allocator, return RMW_RET_INVALID_ARGUMENT);

  rmw_init_options_t copy = *src;
  copy.enclave = nullptr;
  copy.security_options = rmw_get_zero_initialized_security_options();
  copy.discovery_options = rmw_get_zero_initialized_discovery_options();
  rmw_ret_t ret = RMW_RET_OK;
  if (src->enclave) {
    copy.enclave = rcutils_strdup(src->enclave, *allocator);
    if (!copy.enclave) {
      RMW_SET_ERROR_MSG("no memory for the enclave");
      ret = RMW_RET_BAD_ALLOC;
    }
  }
  if (ret == RMW_RET_OK) {
    ret = rmw_security_options_copy(&src->security_options, allocator, &copy.security_options);
  }
  if (ret == RMW_RET_OK) {
    ret = rmw_discovery_options_copy(
      &src->discovery_options, const_cast<rcutils_allocator_t *>(allocator),
      &copy.discovery_options);
  }
  if (ret != RMW_RET_OK) {
    allocator->deallocate(copy.enclave, allocator->state);
    // What was copied is given back; the first failure is the one told.
    rmw_ret_t undone = rmw_security_options_fini(&copy.security_options, allocator);
    undone = rmw_discovery_options_fini(&copy.discovery_options);
    static_cast<void>(undone);
    return ret;
  }
  *dst = copy;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_init_options_fini(rmw_init_options_t * init_options)
{
  RRMW_CHECK_NULL(init_options, RMW_RET_INVALID_ARGUMENT);
  if (!init_options->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected initialized init_options");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_OURS(init_options, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rcutils_allocator_t * allocator = &init_options->allocator;
  RCUTILS_CHECK_ALLOCATOR(allocator, return RMW_RET_INVALID_ARGUMENT);
  allocator->deallocate(init_options->enclave, allocator->state);
  rmw_ret_t ret = rmw_security_options_fini(&init_options->security_options, allocator);
  rmw_ret_t discovery = rmw_discovery_options_fini(&init_options->discovery_options);
  *init_options = rmw_get_zero_initialized_init_options();
  return ret != RMW_RET_OK ? ret : discovery;
}

rmw_ret_t
rmw_init(const rmw_init_options_t * options, rmw_context_t * context)
{
  RRMW_CHECK_NULL(options, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(context, RMW_RET_INVALID_ARGUMENT);
  if (!options->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected initialized init options");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_OURS(options, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (!options->enclave) {
    RMW_SET_ERROR_MSG("expected non-null enclave");
    return RMW_RET_INVALID_ARGUMENT;
  }
  if (context->implementation_identifier) {
    RMW_SET_ERROR_MSG("expected a zero-initialized context");
    return RMW_RET_INVALID_ARGUMENT;
  }
  // No domain said is domain 0.
  size_t domain_id = options->domain_id == RMW_DEFAULT_DOMAIN_ID ? 0 : options->domain_id;
  if (domain_id > UINT32_MAX) {
    RMW_SET_ERROR_MSG("the domain id is too large");
    return RMW_RET_INVALID_ARGUMENT;
  }

  rmw_init_options_t copied = rmw_get_zero_initialized_init_options();
  rmw_ret_t ret = rmw_init_options_copy(options, &copied);
  if (ret != RMW_RET_OK) {
    return ret;
  }
  auto impl = new (std::nothrow) rmw_context_impl_s();
  if (impl) {
    impl->core = rrmw_context_new(
      static_cast<uint32_t>(domain_id), options->enclave,
      options->security_options.security_root_path,
      options->security_options.enforce_security == RMW_SECURITY_ENFORCEMENT_ENFORCE);
  }
  if (!impl || !impl->core) {
    ret = impl ? RMW_RET_ERROR : RMW_RET_BAD_ALLOC;
    delete impl;
    rmw_ret_t undone = rmw_init_options_fini(&copied);
    static_cast<void>(undone);
    RMW_SET_ERROR_MSG(ret == RMW_RET_ERROR ? rrmw_last_error() : "no memory for the context");
    return ret;
  }
  context->instance_id = options->instance_id;
  context->implementation_identifier = rrmw_identifier();
  context->actual_domain_id = domain_id;
  context->options = copied;
  context->impl = impl;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_shutdown(rmw_context_t * context)
{
  RRMW_CHECK_NULL(context, RMW_RET_INVALID_ARGUMENT);
  if (!context->impl) {
    RMW_SET_ERROR_MSG("expected initialized context");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_OURS(context, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  context->impl->is_shutdown = true;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_context_fini(rmw_context_t * context)
{
  RRMW_CHECK_NULL(context, RMW_RET_INVALID_ARGUMENT);
  if (!context->impl) {
    RMW_SET_ERROR_MSG("expected initialized context");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_OURS(context, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (!context->impl->is_shutdown) {
    RMW_SET_ERROR_MSG("context has not been shutdown");
    return RMW_RET_INVALID_ARGUMENT;
  }
  rrmw_context_free(context->impl->core);
  delete context->impl;
  rmw_ret_t ret = rmw_init_options_fini(&context->options);
  *context = rmw_get_zero_initialized_context();
  return ret;
}
}  // extern "C"
