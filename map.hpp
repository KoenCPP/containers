// A re-implementation of std::map as a plain binary search tree. Real ones
// are red-black trees; this one has the same interface but no balancing, so
// sorted input degrades it to O(n).
#pragma once

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace koen {

template <typename Key, typename T, typename Compare = std::less<Key>>
class map {
public:
    using value_type = std::pair<const Key, T>;   // const Key: no corrupting the order through an iterator
    using size_type  = std::size_t;

private:
    struct node {
        value_type kv;
        node* parent;                 // just looks up, owns nothing
        std::unique_ptr<node> left;   // owns everything smaller
        std::unique_ptr<node> right;  // owns everything larger
        node(value_type v, node* p) : kv(std::move(v)), parent(p) {}
    };

    static node* leftmost(node* n)  { while (n->left)  n = n->left.get();  return n; }
    static node* rightmost(node* n) { while (n->right) n = n->right.get(); return n; }

    // in-order neighbours; nullptr past the last one
    static node* successor(node* n) {
        if (n->right) return leftmost(n->right.get());
        node* p = n->parent;
        while (p && p->right.get() == n) { n = p; p = p->parent; }
        return p;
    }
    static node* predecessor(node* n) {
        if (n->left) return rightmost(n->left.get());
        node* p = n->parent;
        while (p && p->left.get() == n) { n = p; p = p->parent; }
        return p;
    }

public:
    // {node*, map*}: null node means end(), the map pointer makes --end() work
    template <bool IsConst>
    class basic_iterator {
    public:
        using value_type        = map::value_type;
        using reference         = std::conditional_t<IsConst, const value_type&, value_type&>;
        using pointer           = std::conditional_t<IsConst, const value_type*, value_type*>;
        using difference_type   = std::ptrdiff_t;
        using iterator_category = std::bidirectional_iterator_tag;

        basic_iterator() = default;

        template <bool WasConst> requires (IsConst && !WasConst)
        basic_iterator(const basic_iterator<WasConst>& o) : n_(o.n_), owner_(o.owner_) {}

        reference operator*()  const { return n_->kv; }
        pointer   operator->() const { return &n_->kv; }

        basic_iterator& operator++() { n_ = successor(n_); return *this; }
        basic_iterator& operator--() {
            n_ = n_ ? predecessor(n_) : rightmost(owner_->root_.get());
            return *this;
        }
        basic_iterator operator++(int) { auto old = *this; ++*this; return old; }
        basic_iterator operator--(int) { auto old = *this; --*this; return old; }

        friend bool operator==(const basic_iterator&, const basic_iterator&) = default;

    private:
        friend map;
        friend basic_iterator<!IsConst>;
        basic_iterator(node* n, const map* m) : n_(n), owner_(m) {}

        node* n_ = nullptr;
        const map* owner_ = nullptr;
    };

    using iterator       = basic_iterator<false>;
    using const_iterator = basic_iterator<true>;

    // deep copy; move leaves the source empty
    map() = default;
    map(std::initializer_list<value_type> init) { for (const auto& v : init) insert(v); }

    map(const map& other) : root_(clone(other.root_.get(), nullptr)), size_(other.size_) {}

    map(map&& other) noexcept
        : root_(std::move(other.root_)), size_(std::exchange(other.size_, 0)) {}

    map& operator=(map other) noexcept { swap(other); return *this; }

    ~map() { clear(); }

    void swap(map& o) noexcept {
        std::swap(comp_, o.comp_);
        std::swap(root_, o.root_);
        std::swap(size_, o.size_);
    }

    // in-order is sorted order
    iterator begin() { return {root_ ? leftmost(root_.get()) : nullptr, this}; }
    const_iterator begin() const { return {root_ ? leftmost(root_.get()) : nullptr, this}; }
    iterator end() { return {nullptr, this}; }
    const_iterator end() const { return {nullptr, this}; }

    bool empty() const { return size_ == 0; }
    size_type size() const { return size_; }

    // no == anywhere: two keys match when neither is less than the other
    iterator find(const Key& key) { return {find_node(key), this}; }
    const_iterator find(const Key& key) const { return {find_node(key), this}; }
    bool contains(const Key& key) const { return find_node(key) != nullptr; }

    T& at(const Key& key) {
        if (node* n = find_node(key)) return n->kv.second;
        throw std::out_of_range("koen::map::at");
    }
    const T& at(const Key& key) const {
        if (node* n = find_node(key)) return n->kv.second;
        throw std::out_of_range("koen::map::at");
    }

    std::pair<iterator, bool> insert(value_type value) {
        auto [slot, parent] = locate(value.first);
        if (*slot) return {iterator(slot->get(), this), false};
        *slot = std::make_unique<node>(std::move(value), parent);
        ++size_;
        return {iterator(slot->get(), this), true};
    }

    // like std: a miss inserts a default T
    T& operator[](const Key& key) {
        auto [slot, parent] = locate(key);
        if (!*slot) {
            *slot = std::make_unique<node>(value_type(key, T{}), parent);
            ++size_;
        }
        return (*slot)->kv.second;
    }

    size_type erase(const Key& key) {
        if (node* n = find_node(key)) { erase(iterator(n, this)); return 1; }
        return 0;
    }

    // relink around the node; nothing else moves
    iterator erase(iterator pos) {
        node* victim = pos.n_;
        iterator next = std::next(pos);   // grab it before we cut

        if (victim->left && victim->right) {
            // two children: lift the successor (never has a left child) into victim's place
            node* succ = next.n_;
            auto& succ_slot = owning_slot(succ);
            auto owned_succ = std::move(succ_slot);
            succ_slot = std::move(owned_succ->right);
            if (succ_slot) succ_slot->parent = owned_succ->parent;

            owned_succ->parent = victim->parent;
            owned_succ->left = std::move(victim->left);
            owned_succ->left->parent = owned_succ.get();
            owned_succ->right = std::move(victim->right);
            if (owned_succ->right) owned_succ->right->parent = owned_succ.get();

            auto& victim_slot = owning_slot(victim);
            auto owned_victim = std::move(victim_slot);
            victim_slot = std::move(owned_succ);   // victim dies at scope end
        } else {
            // zero or one child: the child (or nothing) takes victim's place
            auto& victim_slot = owning_slot(victim);
            auto owned_victim = std::move(victim_slot);
            auto& child = owned_victim->left ? owned_victim->left : owned_victim->right;
            if (child) child->parent = owned_victim->parent;
            victim_slot = std::move(child);
        }
        --size_;
        return next;
    }

    // a loop, not recursion: rotate left children up until the tree is a
    // right-leaning chain, then peel it off one node at a time
    void clear() noexcept {
        std::unique_ptr<node> cur = std::move(root_);
        while (cur) {
            if (cur->left) {
                std::unique_ptr<node> l = std::move(cur->left);
                cur->left = std::move(l->right);
                l->right = std::move(cur);
                cur = std::move(l);
            } else {
                cur = std::move(cur->right);
            }
        }
        size_ = 0;
    }

private:
    // the owning edge where key lives, or the null edge where it would go
    struct locate_result { std::unique_ptr<node>* slot; node* parent; };
    locate_result locate(const Key& key) {
        node* parent = nullptr;
        std::unique_ptr<node>* slot = &root_;
        while (*slot) {
            node* cur = slot->get();
            if      (comp_(key, cur->kv.first)) { parent = cur; slot = &cur->left; }
            else if (comp_(cur->kv.first, key)) { parent = cur; slot = &cur->right; }
            else break;
        }
        return {slot, parent};
    }

    node* find_node(const Key& key) const {
        node* cur = root_.get();
        while (cur) {
            if      (comp_(key, cur->kv.first)) cur = cur->left.get();
            else if (comp_(cur->kv.first, key)) cur = cur->right.get();
            else return cur;
        }
        return nullptr;
    }

    std::unique_ptr<node>& owning_slot(node* n) {
        if (!n->parent) return root_;
        return n->parent->left.get() == n ? n->parent->left : n->parent->right;
    }

    static std::unique_ptr<node> clone(const node* src, node* parent) {
        if (!src) return nullptr;
        auto copy = std::make_unique<node>(src->kv, parent);
        copy->left  = clone(src->left.get(),  copy.get());
        copy->right = clone(src->right.get(), copy.get());
        return copy;
    }

    [[no_unique_address]] Compare comp_{};
    std::unique_ptr<node> root_;
    size_type size_ = 0;
};

}  // namespace koen
