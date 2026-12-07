// Guard conditions and wait sets.

#include <vector>

#include "rmw/allocators.h"

#include "common.hpp"

extern "C"
{
rmw_guard_condition_t *
rmw_create_guard_condition(rmw_context_t * context)
{
  RRMW_CHECK_NULL(context, nullptr);
  RRMW_CHECK_OURS(context, nullptr);
  rmw_guard_condition_t * guard = rmw_guard_condition_allocate();
  if (!guard) {
    RMW_SET_ERROR_MSG("no memory for the guard condition");
    return nullptr;
  }
  guard->implementation_identifier = rrmw_identifier();
  guard->data = rrmw_guard_new();
  guard->context = context;
  return guard;
}

rmw_ret_t
rmw_destroy_guard_condition(rmw_guard_condition_t * guard_condition)
{
  RRMW_CHECK_NULL(guard_condition, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(guard_condition, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_guard_free(static_cast<rrmw_guard *>(guard_condition->data));
  rmw_guard_condition_free(guard_condition);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_trigger_guard_condition(const rmw_guard_condition_t * guard_condition)
{
  RRMW_CHECK_NULL(guard_condition, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(guard_condition, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_guard_trigger(static_cast<const rrmw_guard *>(guard_condition->data));
  return RMW_RET_OK;
}

rmw_wait_set_t *
rmw_create_wait_set(rmw_context_t * context, size_t /*max_conditions*/)
{
  RRMW_CHECK_NULL(context, nullptr);
  RRMW_CHECK_OURS(context, nullptr);
  rmw_wait_set_t * wait_set = rmw_wait_set_allocate();
  if (!wait_set) {
    RMW_SET_ERROR_MSG("no memory for the wait set");
    return nullptr;
  }
  wait_set->implementation_identifier = rrmw_identifier();
  wait_set->guard_conditions = nullptr;
  wait_set->data = rrmw_wait_set_new();
  return wait_set;
}

rmw_ret_t
rmw_destroy_wait_set(rmw_wait_set_t * wait_set)
{
  RRMW_CHECK_NULL(wait_set, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(wait_set, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_wait_set_free(static_cast<rrmw_wait_set *>(wait_set->data));
  rmw_wait_set_free(wait_set);
  return RMW_RET_OK;
}

// The arrays hold the data of the handles (rmw_subscription_t::data and
// so on). On return, what is not ready is NULL.
rmw_ret_t
rmw_wait(
  rmw_subscriptions_t * subscriptions,
  rmw_guard_conditions_t * guard_conditions,
  rmw_services_t * services,
  rmw_clients_t * clients,
  rmw_events_t * events,
  rmw_wait_set_t * wait_set,
  const rmw_time_t * wait_timeout)
{
  RRMW_CHECK_NULL(wait_set, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(wait_set, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  try {
    std::vector<const rrmw_subscription *> ready_subscriptions;
    if (subscriptions) {
      ready_subscriptions.reserve(subscriptions->subscriber_count);
      for (size_t i = 0; i < subscriptions->subscriber_count; ++i) {
        auto data = static_cast<rmw_rustorb::Subscription *>(subscriptions->subscribers[i]);
        ready_subscriptions.push_back(data ? data->core : nullptr);
      }
    }
    std::vector<const rrmw_guard *> ready_guards;
    if (guard_conditions) {
      ready_guards.reserve(guard_conditions->guard_condition_count);
      for (size_t i = 0; i < guard_conditions->guard_condition_count; ++i) {
        ready_guards.push_back(
          static_cast<const rrmw_guard *>(guard_conditions->guard_conditions[i]));
      }
    }
    uint64_t timeout = RRMW_INFINITE;
    if (wait_timeout && wait_timeout->sec < 9223372036u) {
      timeout = wait_timeout->sec * 1000000000u + wait_timeout->nsec;
    }
    std::vector<const rrmw_service *> ready_services;
    if (services) {
      ready_services.reserve(services->service_count);
      for (size_t i = 0; i < services->service_count; ++i) {
        auto data = static_cast<rmw_rustorb::Service *>(services->services[i]);
        ready_services.push_back(data ? data->core : nullptr);
      }
    }
    std::vector<const rrmw_client *> ready_clients;
    if (clients) {
      ready_clients.reserve(clients->client_count);
      for (size_t i = 0; i < clients->client_count; ++i) {
        auto data = static_cast<rmw_rustorb::Client *>(clients->clients[i]);
        ready_clients.push_back(data ? data->core : nullptr);
      }
    }
    // The events are the handles themselves (rmw_event_t *).
    std::vector<const rrmw_event *> ready_events;
    if (events) {
      ready_events.reserve(events->event_count);
      for (size_t i = 0; i < events->event_count; ++i) {
        auto event = static_cast<const rmw_event_t *>(events->events[i]);
        ready_events.push_back(
          event ? static_cast<const rrmw_event *>(event->data) : nullptr);
      }
    }
    int32_t ready = rrmw_wait(
      static_cast<const rrmw_wait_set *>(wait_set->data),
      ready_subscriptions.data(), ready_subscriptions.size(),
      ready_guards.data(), ready_guards.size(),
      ready_services.data(), ready_services.size(),
      ready_clients.data(), ready_clients.size(),
      ready_events.data(), ready_events.size(), timeout);
    if (ready < 0) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
    }
    for (size_t i = 0; i < ready_subscriptions.size(); ++i) {
      if (!ready_subscriptions[i]) {
        subscriptions->subscribers[i] = nullptr;
      }
    }
    for (size_t i = 0; i < ready_guards.size(); ++i) {
      if (!ready_guards[i]) {
        guard_conditions->guard_conditions[i] = nullptr;
      }
    }
    for (size_t i = 0; i < ready_services.size(); ++i) {
      if (!ready_services[i]) {
        services->services[i] = nullptr;
      }
    }
    for (size_t i = 0; i < ready_clients.size(); ++i) {
      if (!ready_clients[i]) {
        clients->clients[i] = nullptr;
      }
    }
    for (size_t i = 0; i < ready_events.size(); ++i) {
      if (!ready_events[i]) {
        events->events[i] = nullptr;
      }
    }
    return ready ? RMW_RET_OK : RMW_RET_TIMEOUT;
  } catch (const std::exception & e) {
    RMW_SET_ERROR_MSG(e.what());
    return RMW_RET_ERROR;
  }
}
}  // extern "C"
