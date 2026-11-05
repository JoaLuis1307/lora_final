#pragma once
#include "../domain/node_registry.h"
namespace gateway {
struct Registration { char id[eco::kNodeIdSize]; uint32_t interval_ms; };
enum class RepositoryResult : uint8_t { Loaded, Empty, Migrated, Corrupt, Unavailable };
RepositoryResult load_registrations(Registration* records, size_t& count);
bool save_registrations(const Registration* records, size_t count);
}
