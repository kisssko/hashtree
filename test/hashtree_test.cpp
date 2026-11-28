#include <cstdlib>
#include <cstdio>
#include <string>
#include <system_error>
#include <vector>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <chrono>
#include <random>

#include <absl/container/flat_hash_map.h>
#include <absl/container/btree_map.h>

#include "hashtree.hpp"

size_t g_mem_used = 0;

template <typename T>
class MallocAlloc
{
    public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using pointer = T*;
    using const_pointer = const T*;
    using reference = T&;
    using const_reference = const T&;

    MallocAlloc() noexcept = default;
    
    template <typename U>
    MallocAlloc(const MallocAlloc<U>&) noexcept {}

    T* allocate(std::size_t n)
    {
        size_t sz = n * sizeof(T);
        void* p = malloc(sz);
        if (!p) throw std::bad_alloc();
        g_mem_used += sz;
        // printf("%s: allocated %zu bytes, used: %zu\n",
        //     __PRETTY_FUNCTION__, sz, g_mem_used);
        return reinterpret_cast<T*>(p);
    }

    void deallocate(T* p, std::size_t n) noexcept
    {
        if (p)
        {
            size_t sz = n * sizeof(T);
            g_mem_used -= sz;
            // printf("%s: deallocated %zu bytes, used: %zu\n",
            //     __PRETTY_FUNCTION__, sz, g_mem_used);
            free(p);
        }
    }

    template <typename U>
    bool operator==(const MallocAlloc<U>&) const noexcept { return true; }
    template <typename U>
    bool operator!=(const MallocAlloc<U>&) const noexcept { return false; }
};

// Plain, lightweight layout for static ROM data
struct Entry {
    uint32_t addr;
    const char* func;
};

// Flat array compiled instantly in fractions of a second
const Entry kLinuxSymbols[] = {
#include "linux_map.h"
};

int main(int argc, char **argv)
{
    // Calculate total symbols in runtime based on array bounds
    size_t total_symbols = sizeof(kLinuxSymbols) / sizeof(Entry);
    printf("Total rv32 kernel symbols detected: %zu\n\n", total_symbols);

    // Initializing empty high-performance containers
    // HashTree<uint32_t, std::string, uint32_t, 8, 4, 8, 5, 1, 1, 1, 1, 1, 1, 1> hash_tree;
    HashTreeA<uint32_t, std::string, uint32_t, MallocAlloc, 8, 4, 8, 5, 1, 1, 1, 1, 1, 1, 1> hash_tree;
    std::map<uint32_t, std::string> std_map;
    std::unordered_map<uint32_t, std::string> std_unmap;
    
    // Добавляем контейнеры Google Abseil
    absl::flat_hash_map<uint32_t, std::string> absl_flat_map;
    absl::btree_map<uint32_t, std::string> absl_btree_map;

    printf("Loading symbols into containers sequentially...\n");

    // Runtime population loop
    auto start_load = std::chrono::high_resolution_clock::now();
    for (size_t i = 0; i < total_symbols; ++i)
    {
        hash_tree[kLinuxSymbols[i].addr] = kLinuxSymbols[i].func;
        std_map[kLinuxSymbols[i].addr] = kLinuxSymbols[i].func;
        std_unmap[kLinuxSymbols[i].addr] = kLinuxSymbols[i].func;
        
        // Заполняем Abseil
        absl_flat_map[kLinuxSymbols[i].addr] = kLinuxSymbols[i].func;
        absl_btree_map[kLinuxSymbols[i].addr] = kLinuxSymbols[i].func;
    }
    auto end_load = std::chrono::high_resolution_clock::now();
    auto duration_load = std::chrono::duration_cast<std::chrono::milliseconds>(end_load - start_load).count();
    
    printf("All containers populated in: %lld ms\n", duration_load);
    printf("Verified HashTree runtime size: %zu elements\n\n", hash_tree.size());

    // Prepare shuffled lookup targets array
    std::vector<uint32_t> addresses;
    addresses.reserve(total_symbols + 3);
    for (size_t i = 0; i < total_symbols; ++i)
    {
        addresses.push_back(kLinuxSymbols[i].addr);
    }
    
    // Inject hardware fault simulation unmapped addresses (lookup misses)
    addresses.push_back(0xc0AAAAAA);
    addresses.push_back(0xc0BBBBBB);
    addresses.push_back(0x00000000);

    // Shuffle using standard C++ random engine with a fixed seed
    std::mt19937 rng(42);
    std::shuffle(addresses.begin(), addresses.end(), rng);
    printf("Shuffled lookup array prepared with %zu targets.\n.\n", addresses.size());

    constexpr int ITERATIONS = 1000000;
    volatile size_t prevent_optimization = 0;

    // ==========================================
    // BENCHMARK 1: std::map (Red-Black Tree)
    // ==========================================
    auto start_map = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i)
    {
        uint32_t addr = addresses[i % addresses.size()];
        auto it = std_map.find(addr);
        if (it != std_map.end()) prevent_optimization += it->second.size();
    }
    auto end_map = std::chrono::high_resolution_clock::now();
    printf("std::map time:         %lld us\n", std::chrono::duration_cast<std::chrono::microseconds>(end_map - start_map).count());

    // ==========================================
    // BENCHMARK 2: std::unordered_map (Hash Table)
    // ==========================================
    auto start_unmap = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i)
    {
        uint32_t addr = addresses[i % addresses.size()];
        auto it = std_unmap.find(addr);
        if (it != std_unmap.end()) prevent_optimization += it->second.size();
    }
    auto end_unmap = std::chrono::high_resolution_clock::now();
    printf("std::unordered_map:    %lld us\n", std::chrono::duration_cast<std::chrono::microseconds>(end_unmap - start_unmap).count());

    // ==========================================
    // BENCHMARK 3: absl::btree_map (B-Tree)
    // ==========================================
    auto start_absl_btree = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i)
    {
        uint32_t addr = addresses[i % addresses.size()];
        auto it = absl_btree_map.find(addr);
        if (it != absl_btree_map.end()) prevent_optimization += it->second.size();
    }
    auto end_absl_btree = std::chrono::high_resolution_clock::now();
    printf("absl::btree_map:       %lld us\n", std::chrono::duration_cast<std::chrono::microseconds>(end_absl_btree - start_absl_btree).count());

    // ==========================================
    // BENCHMARK 4: absl::flat_hash_map (SIMD Hash)
    // ==========================================
    auto start_absl_flat = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i)
    {
        uint32_t addr = addresses[i % addresses.size()];
        auto it = absl_flat_map.find(addr);
        if (it != absl_flat_map.end()) prevent_optimization += it->second.size();
    }
    auto end_absl_flat = std::chrono::high_resolution_clock::now();
    printf("absl::flat_hash_map:   %lld us\n", std::chrono::duration_cast<std::chrono::microseconds>(end_absl_flat - start_absl_flat).count());

    // ==========================================
    // BENCHMARK 5: Custom HashTree (Bitwise Trie)
    // ==========================================
    auto start_tree = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i)
    {
        uint32_t addr = addresses[i % addresses.size()];
        const std::string *symbol = hash_tree.find(addr);
        if (symbol) prevent_optimization += symbol->size();
    }
    auto end_tree = std::chrono::high_resolution_clock::now();
    printf("Custom HashTree:       %lld us\n", std::chrono::duration_cast<std::chrono::microseconds>(end_tree - start_tree).count());

    return 0;
}
