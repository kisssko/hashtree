#pragma once

#include <system_error>
#include <functional>
#include <cassert>
#include <array>
#include <stdexcept>
#include <cstdint>
#include <utility>
#include <variant>
#include <memory>

namespace HashTreeInternal
{
    constexpr bool is_power_of_two(size_t n)
    {
        return n > 0 && (n & (n - 1)) == 0;
    }

    template <size_t TotalBits, size_t StepBits>
    constexpr auto make_uniform_array()
    {
        constexpr size_t Levels = TotalBits / StepBits;
        std::array<size_t, Levels> arr{};
        for (size_t i = 0; i < Levels; ++i)
        {
            arr[i] = StepBits;
        }
        return arr;
    }

    template <size_t... Is>
    constexpr size_t sum_pack()
    {
        return (Is + ...);
    }
}

template <
    typename K,
    typename V,
    typename H,
    template<typename> class Alloc,
    size_t... B>
class HashTree_impl
{
public:
    using key_type = K;
    using mapped_type = V;
    using value_type = std::pair<const K, V>;
    using size_type = std::size_t;
    using hash_type = H;
    using allocator_type = Alloc<std::byte>;

private:
    static constexpr size_t TotalHashBits = sizeof(hash_type) * 8;
    static constexpr size_t ParamsCount = sizeof...(B);

    static_assert(ParamsCount > 0,
                  "At least one splitting param must be provided!");

    template <size_t First, size_t... Rest>
    static constexpr size_t get_first_param() { return First; }
    static constexpr size_t FirstB = get_first_param<B...>();

    static constexpr bool IsUniformConfig = (ParamsCount == 1);

    static_assert(!IsUniformConfig || HashTreeInternal::is_power_of_two(FirstB),
                  "Uniform bit step must be a power of two!");
    static_assert(!IsUniformConfig || (TotalHashBits % FirstB == 0),
                  "Total hash bits must be perfectly divisible "
                  "by the uniform bit step!");
    static_assert(IsUniformConfig || (HashTreeInternal::sum_pack<B...>() == TotalHashBits),
                  "The sum of explicit B parameters must strictly "
                  "equal the total bit-width of hash_type!");

    static constexpr size_t TotalLevels = IsUniformConfig
                                              ? (TotalHashBits / FirstB)
                                              : ParamsCount;

    static constexpr std::array<size_t, TotalLevels> BitsArray = []()
    {
        if constexpr (IsUniformConfig)
        {
            return HashTreeInternal::make_uniform_array<TotalHashBits, FirstB>();
        }
        else
        {
            return std::array<size_t, ParamsCount>{B...};
        }
    }();

    struct Leaf
    {
        value_type data;
        hash_type full_hash;
    };

    // Forward declaration of Node structure
    template <size_t Level>
    struct Node;

    using EdgeType = uintptr_t;

    static constexpr uintptr_t LEAF_TAG = 1ULL;
    static constexpr uintptr_t TAG_MASK = 1ULL;

    // P0: tagged pointer requires the low address bit to be free.
    static_assert(alignof(Leaf) >= 2,
                  "Leaf must be at least 2-byte aligned for tagged pointer");

    static bool is_empty(EdgeType edge) noexcept { return edge == 0; }
    static bool is_leaf(EdgeType edge) noexcept
    {
        return (edge & TAG_MASK) == LEAF_TAG;
    }
    
    static bool is_node(EdgeType edge) noexcept
    {
        return edge != 0 && (edge & TAG_MASK) == 0;
    }

    static Leaf *unmask_leaf(EdgeType edge) noexcept
    {
        return reinterpret_cast<Leaf *>(edge & ~TAG_MASK);
    }

    template <size_t Level>
    static Node<Level> *unmask_node(EdgeType edge) noexcept
    {
        return reinterpret_cast<Node<Level> *>(edge);
    }

    static EdgeType mask_leaf(Leaf *ptr) noexcept
    {
        return reinterpret_cast<uintptr_t>(ptr) | LEAF_TAG;
    }

    template <size_t Level>
    static EdgeType mask_node(Node<Level> *ptr) noexcept
    {
        return reinterpret_cast<uintptr_t>(ptr);
    }

    template <size_t Level>
    void push_down_leaf(Node<Level> *current, Leaf *leaf)
    {
        size_t index = get_branch_index<Level>(leaf->full_hash);
        EdgeType &edge = current->children[index];

        if (is_empty(edge))
        {
            edge = mask_leaf(leaf);
            return;
        }

        if (is_leaf(edge))
        {
            Leaf *sub_old_leaf = unmask_leaf(edge);

            if constexpr (Level + 1 < TotalLevels)
            {
                Node<Level + 1> *next_node = alloc_node<Level + 1>();
                next_node->parent = current;
                next_node->parent_index = index;
                edge = mask_node(next_node);

                push_down_leaf<Level + 1>(next_node, sub_old_leaf);
                push_down_leaf<Level + 1>(next_node, leaf);
            }
            else
            {
                throw std::runtime_error("Hash function failure!");
            }
            return;
        }

        if constexpr (Level + 1 != TotalLevels)
        {
            if (is_node(edge))
            {
                push_down_leaf<Level + 1>(unmask_node<Level + 1>(edge), leaf);
            }
            else
            {
                // P0: edge is non-empty, not a leaf, not a node: memory corruption.
                assert(false && "Corrupted tree state: unexpected edge kind");
            }
        }
        else
        {
            // P0: node on the last level is an invariant violation.
            assert(!is_node(edge) && "Node on the last level: tree invariant violated");
        }
    }

    template <size_t Level>
    struct Node
    {
        static constexpr size_t LevelIndex = Level;
        static constexpr size_t CurrentBits = BitsArray[Level];
        static constexpr size_t BranchFactor = 1ULL << CurrentBits;

        using parent_type = std::conditional_t<Level == 0, void *,
                                               Node<Level - 1> *>;
        parent_type parent{nullptr};

        size_t parent_index{0};

        std::array<EdgeType, BranchFactor> children{};

        bool has_any_children() const
        {
            for (const auto &child : children)
            {
                if (child != 0)
                    return true;
            }
            return false;
        }
    };

    // P0: every Node<L> must have a free low bit for tagged pointer.
    template <size_t... Ls>
    static constexpr bool all_nodes_aligned(std::index_sequence<Ls...>)
    {
        return ((alignof(Node<Ls>) >= 2) && ...);
    }
    static_assert(all_nodes_aligned(std::make_index_sequence<TotalLevels>{}),
                  "All Node<L> must be at least 2-byte aligned for tagged pointer");

    template <size_t TargetLevel>
    static constexpr size_t get_bit_shift()
    {
        size_t shift = 0;
        for (size_t i = 0; i != TargetLevel; ++i)
        {
            shift += BitsArray[i];
        }
        return shift;
    }

    template <size_t Level>
    static size_t get_branch_index(hash_type hash)
    {
        constexpr size_t shift = get_bit_shift<Level>();
        constexpr size_t mask = (1ULL << BitsArray[Level]) - 1;
        return (hash >> shift) & mask;
    }

    // Allocator-aware allocation helpers
    using LeafAlloc = typename std::allocator_traits<allocator_type>::template rebind_alloc<Leaf>;
    template <size_t Level>
    using NodeAlloc = typename std::allocator_traits<allocator_type>::template rebind_alloc<Node<Level>>;

    // Fast path: bypass allocator_traits for std::allocator
    static constexpr bool IsStdAlloc =
        std::is_same_v<allocator_type, std::allocator<std::byte>>;

    allocator_type m_alloc;
    Node<0> *m_root;
    std::hash<K> m_hasher;
    size_type m_count{0};
    V m_default_value{};

    template <size_t Level>
    Node<Level> *alloc_node()
    {
        if constexpr (IsStdAlloc)
        {
            return new Node<Level>();
        }
        else
        {
            NodeAlloc<Level> na(m_alloc);
            Node<Level> *p = na.allocate(1);
            new (p) Node<Level>();
            return p;
        }
    }

    template <size_t Level>
    void free_node(Node<Level> *p) noexcept
    {
        if (!p) return;
        if constexpr (IsStdAlloc)
        {
            delete p;
        }
        else
        {
            p->~Node<Level>();
            NodeAlloc<Level> na(m_alloc);
            na.deallocate(p, 1);
        }
    }

    Leaf *alloc_leaf(const value_type &kv, hash_type h)
    {
        if constexpr (IsStdAlloc)
        {
            return new Leaf{kv, h};
        }
        else
        {
            LeafAlloc la(m_alloc);
            Leaf *p = la.allocate(1);
            new (p) Leaf{kv, h};
            return p;
        }
    }

    void free_leaf(Leaf *p) noexcept
    {
        if (!p) return;
        if constexpr (IsStdAlloc)
        {
            delete p;
        }
        else
        {
            p->~Leaf();
            LeafAlloc la(m_alloc);
            la.deallocate(p, 1);
        }
    }

    template <size_t Level>
    void clear_node_impl(Node<Level> *node)
    {
        if (!node)
            return;
        for (EdgeType edge : node->children)
        {
            if (is_leaf(edge))
            {
                free_leaf(unmask_leaf(edge));
            }
            else if (is_node(edge))
            {
                if constexpr (Level + 1 != TotalLevels)
                {
                    clear_node_impl<Level + 1>(unmask_node<Level + 1>(edge));
                }
            }
        }
        free_node<Level>(node);
    }

    template <size_t Level>
    V &insert_impl(Node<Level> *current, hash_type hash,
                   const K &key, const V &value)
    {
        size_t index = get_branch_index<Level>(hash);
        EdgeType &edge = current->children[index];

        if (is_empty(edge))
        {
            Leaf *new_leaf = alloc_leaf(value_type{key, value}, hash);
            edge = mask_leaf(new_leaf);
            m_count++;
            return new_leaf->data.second;
        }

        if (is_leaf(edge))
        {
            Leaf *old_leaf = unmask_leaf(edge);

            if (old_leaf->data.first == key)
            {
                old_leaf->data.second = value;
                return old_leaf->data.second;
            }

            if constexpr (Level + 1 == TotalLevels)
            {
                throw std::runtime_error("Hash function failure!");
            }
            else
            {
                Node<Level + 1> *next_node = alloc_node<Level + 1>();
                next_node->parent = current;
                next_node->parent_index = index;
                edge = mask_node(next_node);
                push_down_leaf<Level + 1>(next_node, old_leaf);

                return insert_impl<Level + 1>(next_node, hash, key, value);
            }
        }

        if constexpr (Level + 1 != TotalLevels)
        {
            if (is_node(edge))
            {
                return insert_impl<Level + 1>(unmask_node<Level + 1>(edge),
                                              hash, key, value);
            }
        }

        assert(false && "Node on the last level: tree invariant violated");
        throw std::runtime_error("HashTree: corrupted tree state (node on last level)");
    }

    template <size_t Level>
    V *find_impl(const Node<Level> *current, hash_type hash, const K &key) const
    {
        if (!current)
            return nullptr;

        size_t index = get_branch_index<Level>(hash);
        EdgeType edge = current->children[index];

        if (is_empty(edge))
        {
            return nullptr;
        }

        if (is_leaf(edge))
        {
            Leaf *leaf = unmask_leaf(edge);
            if (leaf->full_hash == hash && leaf->data.first == key)
            {
                return const_cast<V *>(&leaf->data.second);
            }
            return nullptr;
        }

        if constexpr (Level + 1 != TotalLevels)
        {
            if (is_node(edge))
            {
                return find_impl<Level + 1>(unmask_node<Level + 1>(edge),
                                            hash, key);
            }
        }
        return nullptr;
    }

    template <size_t Level>
    bool erase_impl(Node<Level> *current, hash_type hash, const K &key, bool &erased)
    {
        if (!current)
            return false;

        size_t index = get_branch_index<Level>(hash);
        EdgeType edge = current->children[index];

        if (is_empty(edge))
        {
            return false;
        }

        if (is_leaf(edge))
        {
            Leaf *leaf = unmask_leaf(edge);
            if (leaf->full_hash == hash && leaf->data.first == key)
            {
                free_leaf(leaf);
                current->children[index] = 0;
                m_count--;
                erased = true;
                return true;
            }
            return false;
        }

        if constexpr (Level + 1 != TotalLevels)
        {
            if (is_node(edge))
            {
                Node<Level + 1> *next_node = unmask_node<Level + 1>(edge);
                bool did_modify = erase_impl<Level + 1>(next_node,
                                                        hash, key, erased);

                if (did_modify && !next_node->has_any_children())
                {
                    free_node<Level + 1>(next_node);
                    current->children[index] = 0;
                    return true;
                }
            }
            else
            {
                assert(false && "Corrupted tree state: unexpected edge kind");
            }
        }
        else
        {
            assert(!is_node(edge) && "Node on the last level: tree invariant violated");
        }
        return false;
    }

private:
    template <typename IndexSequence, bool IsConst>
    struct VariantGenerator;

    template <size_t... Is, bool IsConst>
    struct VariantGenerator<std::index_sequence<Is...>, IsConst>
    {
        using pointer_type =
            std::conditional_t<IsConst,
                               std::variant<const Node<Is> *...>,
                               std::variant<Node<Is> *...>>;
    };

public:
    using AnyNodePtr = typename VariantGenerator<
        std::make_index_sequence<TotalLevels>, false>::pointer_type;
    using AnyNodeConstPtr = typename VariantGenerator<
        std::make_index_sequence<TotalLevels>, true>::pointer_type;

    // Universal Template Iterator Implementation
    template <bool IsConst>
    class IteratorImpl
    {
    private:
        using leaf_ptr = std::conditional_t<IsConst, const Leaf *, Leaf *>;
        using node_variant = std::conditional_t<IsConst, AnyNodeConstPtr, AnyNodePtr>;

    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::pair<const K, V>;
        using difference_type = std::ptrdiff_t;
        using pointer = std::conditional_t<IsConst, const value_type *, value_type *>;
        using reference = std::conditional_t<IsConst, const value_type &, value_type &>;

    private:
        leaf_ptr m_current_leaf{nullptr};
        node_variant m_current_node;
        size_t m_current_index{0};

        template <size_t CurrentLevel>
        void descend_impl(EdgeType edge)
        {
            if constexpr (CurrentLevel + 1 < TotalLevels)
            {
                auto *next_node = unmask_node<CurrentLevel + 1>(edge);
                m_current_node = next_node;
                m_current_index = 0;

                EdgeType first_child = next_node->children[0];
                if (is_leaf(first_child))
                {
                    m_current_leaf = unmask_leaf(first_child);
                }
                else if (is_node(first_child))
                {
                    descend_impl<CurrentLevel + 1>(first_child);
                }
                else
                {
                    advance_current_level();
                }
            }
        }

        // Search the rest of children array on the active level
        void advance_current_level()
        {
            std::visit([this](auto *node)
            {
                m_current_index++;
                while (m_current_index < node->BranchFactor)
                {
                    EdgeType edge = node->children[m_current_index];
                    if (is_leaf(edge))
                    {
                        m_current_leaf = unmask_leaf(edge);
                        return;
                    }
                    if (is_node(edge))
                    {
                        descend_impl<std::decay_t<decltype(*node)>::LevelIndex>(edge);
                        return;
                    }
                    m_current_index++;
                }

                // If active level is fully exhausted, trigger step-up to parent Node
                using node_type = std::remove_pointer_t<std::decay_t<decltype(node)>>;
                if constexpr (node_type::LevelIndex > 0)
                {
                    m_current_index = node->parent_index;
                    
                    // FIXED: Safe runtime step-up to parent via direct runtime initialization.
                    // This constructs a valid std::variant implicitly based on the parent's exact type,
                    // skipping forbidden pointer-level variant casts.
                    m_current_node = node->parent;
                    
                    advance_current_level();
                }
                else
                {
                    m_current_leaf = nullptr; // End of Tree reached
                }
            }, m_current_node);
        }

    public:
        IteratorImpl(leaf_ptr leaf, node_variant node, size_t index)
            : m_current_leaf(leaf), m_current_node(node), m_current_index(index) {}

        // Allow implicit conversion from mutable iterator to const_iterator
        template <bool OtherConst, typename = std::enable_if_t<IsConst && !OtherConst>>
        IteratorImpl(const IteratorImpl<OtherConst> &other)
            : m_current_leaf(other.get_leaf()),
              m_current_node(other.get_node()),
              m_current_index(other.get_index()) {}

        reference operator*() const { return m_current_leaf->data; }
        pointer operator->() const { return &m_current_leaf->data; }

        bool operator==(const IteratorImpl &other) const { return m_current_leaf == other.m_current_leaf; }
        bool operator!=(const IteratorImpl &other) const { return !(*this == other); }

        IteratorImpl &operator++()
        {
            if (m_current_leaf)
                advance_current_level();
            return *this;
        }

        leaf_ptr get_leaf() const { return m_current_leaf; }
        node_variant get_node() const { return m_current_node; }
        size_t get_index() const { return m_current_index; }
    };

    // Standard STL-compliant aliases
    using iterator = IteratorImpl<false>;
    using const_iterator = IteratorImpl<true>;

private:
    template <size_t Level, bool IsConst>
    auto search_leftmost_impl(std::conditional_t<IsConst, const Node<Level> *, Node<Level> *> node) const
    {
        for (size_t i = 0; i < node->BranchFactor; ++i)
        {
            EdgeType edge = node->children[i];
            if (is_leaf(edge))
            {
                return IteratorImpl<IsConst>(unmask_leaf(edge), node, i);
            }
            if (is_node(edge))
            {
                if constexpr (Level + 1 < TotalLevels)
                    return search_leftmost_impl<Level + 1, IsConst>(
                        unmask_node<Level + 1>(edge));
            }
        }

        if constexpr (IsConst)
            return end();
        else
            return const_cast<HashTree_impl*>(this)->end_non_const();
    }

    iterator end_non_const()
    {
        return iterator(nullptr, static_cast<Node<0> *>(nullptr), 0);
    }

public:
    // Constructors
    HashTree_impl() : m_alloc(), m_root(alloc_node<0>()) {}
    explicit HashTree_impl(allocator_type a) : m_alloc(std::move(a)), m_root(alloc_node<0>()) {}

    HashTree_impl(const std::initializer_list<std::pair<K, V>> &init)
        : m_alloc(), m_root(alloc_node<0>())
    {
        for (const auto &kv : init)
            insert_or_assign(kv.first, kv.second);
    }

    ~HashTree_impl() { clear(); }

    // P0: we own a raw tree - copying is forbidden (double-free otherwise).
    HashTree_impl(const HashTree_impl &) = delete;
    HashTree_impl &operator=(const HashTree_impl &) = delete;

    // P0: move steals the root and nulls the source. noexcept for containers.
    HashTree_impl(HashTree_impl &&other) noexcept
        : m_alloc(std::move(other.m_alloc)),
          m_root(other.m_root),
          m_hasher(std::move(other.m_hasher)),
          m_count(other.m_count),
          m_default_value(std::move(other.m_default_value))
    {
        other.m_root = nullptr;
        other.m_count = 0;
    }

    HashTree_impl &operator=(HashTree_impl &&other) noexcept
    {
        if (this != &other)
        {
            clear();
            m_alloc = std::move(other.m_alloc);
            m_root = other.m_root;
            m_hasher = std::move(other.m_hasher);
            m_count = other.m_count;
            m_default_value = std::move(other.m_default_value);
            other.m_root = nullptr;
            other.m_count = 0;
        }
        return *this;
    }

    HashTree_impl &operator=(const std::initializer_list<std::pair<K, V>> &init)
    {
        clear();
        for (const auto &kv : init)
        {
            insert_or_assign(kv.first, kv.second);
        }
        return *this;
    }

    void clear() noexcept
    {
        if (m_root)
        {
            clear_node_impl<0>(m_root);
            m_root = nullptr;
        }
        m_count = 0;
    }

    size_type size() const noexcept { return m_count; }
    bool empty() const noexcept { return !m_count; }

    allocator_type get_allocator() const noexcept { return m_alloc; }

    bool insert_or_assign(const K &key, const V &value)
    {
        if (!m_root)
            m_root = alloc_node<0>();
        hash_type hash = m_hasher(key);
        insert_impl<0>(m_root, hash, key, value);
        return true;
    }

    V &operator[](const K &key)
    {
        if (!m_root)
            m_root = alloc_node<0>();
        hash_type hash = m_hasher(key);
        return insert_impl<0>(m_root, hash, key, V{});
    }

    V *find(const K &key)
    {
        if (!m_root)
            return nullptr;
        hash_type hash = m_hasher(key);
        return const_cast<V *>(find_impl<0>(m_root, hash, key));
    }

    const V *find(const K &key) const
    {
        if (!m_root)
            return nullptr;
        hash_type hash = m_hasher(key);
        return find_impl<0>(m_root, hash, key);
    }

    V &at(const K &key)
    {
        if (!m_root)
            throw std::out_of_range("HashTree::at");
        hash_type hash = m_hasher(key);
        V *res = find_impl<0>(m_root, hash, key);
        if (!res)
            throw std::out_of_range("HashTree::at");
        return *res;
    }

    const V &at(const K &key) const
    {
        if (!m_root)
            throw std::out_of_range("HashTree::at");
        hash_type hash = m_hasher(key);
        const V *res = find_impl<0>(m_root, hash, key);
        if (!res)
            throw std::out_of_range("HashTree::at");
        return *res;
    }

    const V &at(const K &key, std::error_code &ec) const noexcept
    {
        if (!m_root)
        {
            ec = std::make_error_code(std::errc::invalid_argument);
            return m_default_value;
        }
        hash_type hash = m_hasher(key);
        const V *res = find_impl<0>(m_root, hash, key);
        if (!res)
        {
            ec = std::make_error_code(std::errc::invalid_argument);
            return m_default_value;
        }
        ec.clear();
        return *res;
    }

    size_type erase(const K &key)
    {
        if (!m_root)
            return 0;
        hash_type hash = m_hasher(key);
        bool erased = false;
        erase_impl<0>(m_root, hash, key, erased);
        return erased ? 1 : 0;
    }

    // Mutable iterator overloads for element modification
    iterator begin()
    {
        if (!m_root || m_count == 0)
            return end();
        return search_leftmost_impl<0, false>(m_root);
    }

    iterator end() { return end_non_const(); }

    // Immutable iterator overloads for read-only tracking
    const_iterator begin() const
    {
        if (!m_root || m_count == 0)
            return end();
        return search_leftmost_impl<0, true>(m_root);
    }

    const_iterator end() const
    {
        return const_iterator(nullptr, static_cast<const Node<0> *>(nullptr), 0);
    }

    // Explicit cbegin/cend compliance
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
};

// ============================================================
// Public wrappers over HashTree_impl
// ============================================================

// Default: std::allocator (keeps the original signature)
template <typename K, typename V, typename H, size_t... B>
class HashTree : public HashTree_impl<K, V, H, std::allocator, B...>
{
    using Base = HashTree_impl<K, V, H, std::allocator, B...>;
public:
    using Base::Base;
    using Base::operator=;
};

// General: any STL-style allocator template
template <typename K, typename V, typename H,
          template<typename> class Alloc, size_t... B>
class HashTreeA : public HashTree_impl<K, V, H, Alloc, B...>
{
    using Base = HashTree_impl<K, V, H, Alloc, B...>;
public:
    using Base::Base;
    using Base::operator=;
};
