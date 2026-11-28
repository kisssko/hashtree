# HashTree (Beta)

**HashTree** is a high-performance, header-only C++17 associative container based on a bitwise trie (radix tree). It is designed for deterministic performance, memory predictability, and compatibility with bare-metal and embedded systems.

Unlike hash tables (`std::unordered_map`), HashTree guarantees **O(TotalLevels)** worst-case lookup and insertion times with no rehashing, no amortization spikes, and no dynamic memory fragmentation (when used with a custom allocator).

## Features

- **Header-only:** Just drop `hashtree.hpp` into your project.
- **STL-compatible allocators:** Works out of the box with `std::allocator`, or plug in your own stateful allocator (e.g., a static bump allocator for bare-metal).
- **Tagged pointers:** Uses the lowest bit of pointers to distinguish leaf nodes from internal nodes, saving memory and improving cache locality.
- **Deterministic memory:** No hidden allocations, no rehash.
- **Customizable branching factor:** Template parameters `B...` allow you to tune the tree depth and node size for your specific data distribution.

## Performance (Benchmark)

Tested on 18,781 Linux kernel symbols (`uint32_t` keys) with 1,000,000 random lookups (including misses).

*Environment: Windows, MinGW GCC, `-O2`, debug asserts enabled. Average of multiple runs.*

| Container | Time (µs) | Relative to fastest |
| :--- | :--- | :--- |
| `std::map` | ~133,500 | 18.3x slower |
| `absl::btree_map` | ~100,000 | 13.7x slower |
| `std::unordered_map` | ~24,000 | 3.3x slower |
| `absl::flat_hash_map` | ~7,300 | 1.0x (baseline) |
| **Custom HashTree** | **~7,500** | **1.03x** |

> *Note: Abseil libraries were used as a high-performance baseline.*

## Usage

```cpp
#include "hashtree.hpp"
#include <string>
#include <cstdint>

int main(int argc, char **argv)
{
    // The configuration from test example: 8+4+8+5 bits branching
    HashTree<uint32_t, std::string, uint32_t, 8, 4, 8, 5, 1, 1, 1, 1, 1, 1, 1> tree;
    
    tree[0x1000] = "init";
    tree[0x2000] = "kernel";
    
    if (const std::string* val = tree.find(0x1000))
    {
        // ...
    }
    
    return 0;
}
