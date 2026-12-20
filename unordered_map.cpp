// A small hash map with separate chaining, in the spirit of std::unordered_map.
// Build: g++ -std=c++20 -Wall -Wextra -o umap unordered_map.cpp

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace koen {

template <typename Key, typename T, typename Hash = std::hash<Key>,
          typename KeyEqual = std::equal_to<Key>>
class unordered_map {
public:
    using value_type = std::pair<const Key, T>;
    using size_type  = std::size_t;

private:
    struct node {
        value_type kv;
        std::size_t bucket_idx;
        node* prev = nullptr;        // just looks back, owns nothing
        std::unique_ptr<node> next;  // owns the rest of the chain
        node(value_type v, std::size_t idx) : kv(std::move(v)), bucket_idx(idx) {}
    };

    static constexpr std::size_t kInitialBuckets = 8;

    static node* first_node(const unordered_map* owner) {
        for (auto& head : owner->buckets_)
            if (head) return head.get();
        return nullptr;
    }

    // next in the chain, or hop to the next non-empty bucket
    static node* advance(node* n, const unordered_map* owner) {
        if (n->next) return n->next.get();
        for (std::size_t i = n->bucket_idx + 1; i < owner->buckets_.size(); ++i)
            if (owner->buckets_[i]) return owner->buckets_[i].get();
        return nullptr;
    }

public:
    // iterator and const_iterator from one template
    template <bool IsConst>
    class basic_iterator {
    public:
        using value_type        = unordered_map::value_type;
        using reference         = std::conditional_t<IsConst, const value_type&, value_type&>;
        using pointer           = std::conditional_t<IsConst, const value_type*, value_type*>;
        using difference_type   = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;

        basic_iterator() = default;

        template <bool WasConst> requires (IsConst && !WasConst)
        basic_iterator(const basic_iterator<WasConst>& o) : n_(o.n_), owner_(o.owner_) {}

        reference operator*()  const { return n_->kv; }
        pointer   operator->() const { return &n_->kv; }

        basic_iterator& operator++() { n_ = advance(n_, owner_); return *this; }
        basic_iterator operator++(int) { auto old = *this; ++*this; return old; }

        friend bool operator==(const basic_iterator&, const basic_iterator&) = default;

    private:
        friend unordered_map;
        friend basic_iterator<!IsConst>;
        basic_iterator(node* n, const unordered_map* m) : n_(n), owner_(m) {}

        node* n_ = nullptr;
        const unordered_map* owner_ = nullptr;
    };

    using iterator       = basic_iterator<false>;
    using const_iterator = basic_iterator<true>;

    // deep copy; move leaves the source empty
    unordered_map() = default;
    unordered_map(std::initializer_list<value_type> init) { for (auto v : init) insert(std::move(v)); }

    unordered_map(const unordered_map& other)
        : hash_(other.hash_), eq_(other.eq_), max_load_factor_(other.max_load_factor_),
          buckets_(other.buckets_.size()), size_(other.size_) {
        for (std::size_t i = 0; i < other.buckets_.size(); ++i)
            buckets_[i] = clone_chain(other.buckets_[i].get());
    }

    unordered_map(unordered_map&& other) noexcept
        : hash_(std::move(other.hash_)), eq_(std::move(other.eq_)),
          max_load_factor_(other.max_load_factor_),
          buckets_(std::move(other.buckets_)), size_(std::exchange(other.size_, 0)) {}

    unordered_map& operator=(unordered_map other) noexcept { swap(other); return *this; }

    ~unordered_map() { clear(); }

    void swap(unordered_map& o) noexcept {
        std::swap(hash_, o.hash_);
        std::swap(eq_, o.eq_);
        std::swap(max_load_factor_, o.max_load_factor_);
        std::swap(buckets_, o.buckets_);
        std::swap(size_, o.size_);
    }

    iterator begin() { return {first_node(this), this}; }
    const_iterator begin() const { return {first_node(this), this}; }
    iterator end() { return {nullptr, this}; }
    const_iterator end() const { return {nullptr, this}; }

    bool empty() const { return size_ == 0; }
    size_type size() const { return size_; }
    size_type bucket_count() const { return buckets_.size(); }
    float load_factor() const {
        return buckets_.empty() ? 0.0f : static_cast<float>(size_) / buckets_.size();
    }
    float max_load_factor() const { return max_load_factor_; }

    iterator find(const Key& key) { return {find_node(key), this}; }
    const_iterator find(const Key& key) const { return {find_node(key), this}; }
    bool contains(const Key& key) const { return find_node(key) != nullptr; }

    T& at(const Key& key) {
        if (node* n = find_node(key)) return n->kv.second;
        throw std::out_of_range("koen::unordered_map::at");
    }
    const T& at(const Key& key) const {
        if (node* n = find_node(key)) return n->kv.second;
        throw std::out_of_range("koen::unordered_map::at");
    }

    std::pair<iterator, bool> insert(value_type value) {
        maybe_grow();
        std::size_t idx = bucket_index(value.first);
        for (node* n = buckets_[idx].get(); n; n = n->next.get())
            if (eq_(n->kv.first, value.first)) return {iterator(n, this), false};

        auto new_node = std::make_unique<node>(std::move(value), idx);
        new_node->next = std::move(buckets_[idx]);
        if (new_node->next) new_node->next->prev = new_node.get();
        node* raw = new_node.get();
        buckets_[idx] = std::move(new_node);
        ++size_;
        return {iterator(raw, this), true};
    }

    // like std: a miss inserts a default T
    T& operator[](const Key& key) {
        maybe_grow();
        std::size_t idx = bucket_index(key);
        for (node* n = buckets_[idx].get(); n; n = n->next.get())
            if (eq_(n->kv.first, key)) return n->kv.second;

        auto new_node = std::make_unique<node>(value_type(key, T{}), idx);
        new_node->next = std::move(buckets_[idx]);
        if (new_node->next) new_node->next->prev = new_node.get();
        node* raw = new_node.get();
        buckets_[idx] = std::move(new_node);
        ++size_;
        return raw->kv.second;
    }

    size_type erase(const Key& key) {
        if (node* n = find_node(key)) { erase(iterator(n, this)); return 1; }
        return 0;
    }

    // unlink one node; nothing else moves
    iterator erase(iterator pos) {
        node* victim = pos.n_;
        iterator next = std::next(pos);  // grab it before we cut

        auto& slot = owning_slot(victim);
        auto owned = std::move(slot);     // now we own it
        slot = std::move(owned->next);
        if (slot) slot->prev = owned->prev;
        --size_;
        return next;                      // owned dies here
    }

    // a loop, not recursion, so a long chain can't blow the stack
    void clear() noexcept {
        for (auto& head : buckets_) {
            std::unique_ptr<node> cur = std::move(head);
            while (cur) cur = std::move(cur->next);
        }
        size_ = 0;
    }

private:
    std::size_t bucket_index(const Key& key) const { return hash_(key) % buckets_.size(); }

    node* find_node(const Key& key) const {
        if (buckets_.empty()) return nullptr;
        std::size_t idx = bucket_index(key);
        for (node* n = buckets_[idx].get(); n; n = n->next.get())
            if (eq_(n->kv.first, key)) return n;
        return nullptr;
    }

    // whoever owns n: a bucket head, or the previous node's next
    std::unique_ptr<node>& owning_slot(node* n) {
        if (!n->prev) return buckets_[n->bucket_idx];
        return n->prev->next;
    }

    static std::unique_ptr<node> clone_chain(const node* src) {
        if (!src) return nullptr;
        auto copy = std::make_unique<node>(src->kv, src->bucket_idx);
        copy->next = clone_chain(src->next.get());
        if (copy->next) copy->next->prev = copy.get();
        return copy;
    }

    void rehash(std::size_t new_bucket_count) {
        std::vector<std::unique_ptr<node>> new_buckets(new_bucket_count);
        for (auto& head : buckets_) {
            std::unique_ptr<node> cur = std::move(head);
            while (cur) {
                std::unique_ptr<node> rest = std::move(cur->next); // detach first
                std::size_t idx = hash_(cur->kv.first) % new_bucket_count;
                cur->bucket_idx = idx;
                cur->prev = nullptr;
                cur->next = std::move(new_buckets[idx]);
                if (cur->next) cur->next->prev = cur.get();
                new_buckets[idx] = std::move(cur);
                cur = std::move(rest);
            }
        }
        buckets_ = std::move(new_buckets);
    }

    void maybe_grow() {
        if (buckets_.empty()) { buckets_.resize(kInitialBuckets); return; }
        float projected = static_cast<float>(size_ + 1) / static_cast<float>(buckets_.size());
        if (projected > max_load_factor_) rehash(buckets_.size() * 2);
    }

    [[no_unique_address]] Hash hash_{};
    [[no_unique_address]] KeyEqual eq_{};
    float max_load_factor_ = 1.0f;
    std::vector<std::unique_ptr<node>> buckets_;
    size_type size_ = 0;
};

}  // namespace koen

int main() {
    koen::unordered_map<std::string, int> votes{{"mango", 2}, {"apple", 1}, {"pear", 1}};

    votes["cherry"] = 3;

    auto [it, inserted] = votes.insert({"mango", 999});  // already there
    std::cout << "re-insert mango: inserted=" << std::boolalpha << inserted
              << ", value still " << it->second << "\n\n";

    for (const auto& [fruit, n] : votes)  // order is whatever the hashes say
        std::cout << fruit << " -> " << n << '\n';

    if (!votes.contains("durian"))
        std::cout << "\nno durian (find/contains never insert)\n";

    for (auto pos = votes.begin(); pos != votes.end();)
        pos = (pos->second < 2) ? votes.erase(pos) : std::next(pos);
    std::cout << "after erasing single votes, size = " << votes.size() << '\n';

    std::cout << "bucket_count = " << votes.bucket_count()
              << ", load_factor = " << votes.load_factor() << '\n';

    koen::unordered_map<std::string, int> copy = votes;
    copy["kiwi"] = 5;
    std::cout << "copy has " << copy.size() << " entries, original still has "
              << votes.size() << " (deep copy, not aliased)\n";
}
