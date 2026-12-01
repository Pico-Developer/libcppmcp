// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace NotesServerExample {

/**
 * @brief One stored note.
 */
struct Note {
  std::string id;     // Stable identifier, e.g. "note-1".
  std::string title;  // Short human-readable title.
  std::string body;   // Free-form note text.
};

/**
 * @brief A tiny in-memory, thread-safe note database.
 *
 * The MCP server can handle several requests at the same time, so every method
 * that touches the shared `notes_` map locks `mutex_` first. This is the single
 * source of truth that every Tool, Resource, and Prompt in the example reads
 * from or writes to.
 */
class NoteStore {
 public:
  /**
   * @brief Adds a note and returns its generated id.
   */
  std::string add(const std::string &title, const std::string &body);

  /**
   * @brief Removes a note by id. Returns true when a note was removed.
   */
  bool remove(const std::string &id);

  /**
   * @brief Returns a copy of the note with `id`, or nullopt when absent.
   */
  std::optional<Note> get(const std::string &id) const;

  /**
   * @brief Returns a snapshot copy of all notes (safe to iterate lock-free).
   */
  std::vector<Note> list() const;

 private:
  mutable std::mutex mutex_;
  std::map<std::string, Note> notes_;
  std::uint64_t next_id_ = 1;
};

}  // namespace NotesServerExample
