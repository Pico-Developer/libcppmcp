// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"
#include "common/MRTR.h"

#include <optional>
#include <string>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for inline MRTR input request events.
 */
namespace InputRequestEventHelper {
/**
 * @brief Reports whether the event requires an input response.
 * @param event Event to inspect.
 * @return True for sampling, elicitation, roots, or custom requests.
 */
bool matches(const ClientEvent &event);

/**
 * @brief Extracts the server-assigned input key.
 * @param event MRTR input event.
 * @return Key, or nullopt.
 */
std::optional<std::string> key(const ClientEvent &event);

/**
 * @brief Returns the complete input request object.
 * @param event MRTR input event.
 * @return Owned serialized request object, or nullopt.
 */
std::optional<std::string> requestJsonObj(const ClientEvent &event);

/**
 * @brief Returns the input request params object.
 * @param event MRTR input event.
 * @return Owned serialized params object, or nullopt.
 */
std::optional<std::string> paramsJsonObj(const ClientEvent &event);

/**
 * @brief Parses the complete typed input request.
 * @param event MRTR input event.
 * @return Owned canonical or custom request, or nullopt when malformed.
 */
std::optional<CppMcp::InputRequest> inputRequest(const ClientEvent &event);

/**
 * @brief Extracts a canonical sampling request.
 * @param event `SamplingRequest` event.
 * @return Owned sampling request, or nullopt.
 */
std::optional<CppMcp::CreateMessageRequest> sampling(const ClientEvent &event);

/**
 * @brief Extracts a canonical elicitation request.
 * @param event `ElicitationRequest` event.
 * @return Owned elicitation request, or nullopt.
 */
std::optional<CppMcp::ElicitRequest> elicitation(const ClientEvent &event);

/**
 * @brief Extracts a canonical roots request.
 * @param event `RootsRequest` event.
 * @return Owned roots request, or nullopt.
 */
std::optional<CppMcp::ListRootsRequest> roots(const ClientEvent &event);

/**
 * @brief Extracts an extension-defined custom input request.
 * @param event `CustomRequest` event.
 * @return Owned custom request, or nullopt.
 */
std::optional<CppMcp::CustomInputRequest> custom(const ClientEvent &event);

/**
 * @brief Extracts the opaque request state when present.
 * @param event MRTR input event.
 * @return Request state, or nullopt.
 *
 * Applications should not parse or modify this value.
 */
std::optional<std::string> requestState(const ClientEvent &event);

/**
 * @brief Reports whether the input request is extension-defined.
 * @param event Event to inspect.
 * @return True for `ClientEventType::CustomRequest`.
 */
bool isCustom(const ClientEvent &event);

}  // namespace InputRequestEventHelper

}  // namespace CppMcpClient
