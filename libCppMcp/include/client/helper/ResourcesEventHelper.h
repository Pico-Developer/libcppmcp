// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for Resource list, template, and read events.
 */
namespace ResourcesEventHelper {
/**
 * @brief Returns the Resource definition array from `resources/list`.
 * @param event Successful Resource list event.
 * @return Owned typed list result, or nullopt when malformed.
 */
std::optional<CppMcp::ListResourcesResult> listResult(const ClientEvent &event);

/**
 * @brief Extracts Resource URIs from `resources/list`.
 * @param event Successful Resource list event.
 * @return URI strings in wire order, or empty when the result is malformed.
 */
std::vector<std::string> uris(const ClientEvent &event);

/**
 * @brief Extracts Resource names from `resources/list`.
 * @param event Successful Resource list event.
 * @return Name strings in wire order, or empty when the result is malformed.
 */
std::vector<std::string> names(const ClientEvent &event);

/**
 * @brief Finds a Resource definition by exact URI.
 * @param event Successful Resource list event.
 * @param uri Resource URI.
 * @return Owned Resource definition, or nullopt.
 */
std::optional<CppMcp::ResourceDefinition> findByUri(const ClientEvent &event,
                                                    const std::string &uri);

/**
 * @brief Returns the Resource Template array.
 * @param event Successful `resources/templates/list` event.
 * @return Owned typed template-list result, or nullopt when malformed.
 */
std::optional<CppMcp::ListResourceTemplatesResult> templateListResult(
    const ClientEvent &event);

/**
 * @brief Extracts URI template strings.
 * @param event Successful Resource Template list event.
 * @return Template strings in wire order, or empty when malformed.
 */
std::vector<std::string> uriTemplates(const ClientEvent &event);

/**
 * @brief Returns the Resource contents array.
 * @param event Successful `resources/read` event.
 * @return Owned typed read result, or nullopt when malformed.
 */
std::optional<CppMcp::ReadResourceResult> readResult(const ClientEvent &event);

/**
 * @brief Extracts text from text Resource contents.
 * @param event Successful Resource read event.
 * @return Text values in wire order; blob contents are skipped.
 */
std::vector<std::string> textContents(const ClientEvent &event);

/**
 * @brief Extracts base64 blob strings from blob Resource contents.
 * @param event Successful Resource read event.
 * @return Blob values in wire order; text contents are skipped.
 */
std::vector<std::string> blobContents(const ClientEvent &event);
}  // namespace ResourcesEventHelper

}  // namespace CppMcpClient
