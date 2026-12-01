// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "NoteStore.h"

namespace NotesServerExample {

std::string NoteStore::add(const std::string &title, const std::string &body) {
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string id = "note-" + std::to_string(next_id_++);
  notes_[id] = Note{id, title, body};
  return id;
}

bool NoteStore::remove(const std::string &id) {
  std::lock_guard<std::mutex> lock(mutex_);
  return notes_.erase(id) > 0;
}

std::optional<Note> NoteStore::get(const std::string &id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = notes_.find(id);
  if (it == notes_.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::vector<Note> NoteStore::list() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<Note> result;
  result.reserve(notes_.size());
  for (const auto &note : notes_) {
    result.push_back(note.second);
  }
  return result;
}

}  // namespace NotesServerExample
