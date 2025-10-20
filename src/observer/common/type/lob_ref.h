/*
 * Copyright (c) 2025.
 *
 * Definitions for Large Object (LOB) references stored inside table records.
 */
#pragma once

#include <cstdint>

// Maximum payload size for TEXT columns, aligned with MySQL TEXT type.
static constexpr uint32_t TEXT_MAX_LENGTH = 65535;

// Reference to out-of-line stored data in the LOB file.
struct LobRef
{
  int64_t  offset  = -1;      // file offset where the payload begins, -1 for empty
  uint32_t length  = 0;       // payload length in bytes
  uint32_t reserved = 0;      // reserved for future use / padding
};

static constexpr size_t LOB_REF_SIZE = sizeof(LobRef);

inline bool lob_ref_valid(const LobRef &ref) { return ref.offset >= 0 && ref.length > 0; }

inline LobRef make_lob_ref(int64_t offset, uint32_t length)
{
  LobRef ref;
  ref.offset  = offset;
  ref.length  = length;
  ref.reserved = 0;
  return ref;
}
