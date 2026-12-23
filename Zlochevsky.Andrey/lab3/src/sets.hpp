#pragma once

#include "sync.hpp"

class CoarseSet {
public:
    CoarseSet() = default;
    CoarseSet(const CoarseSet&) = delete;
    CoarseSet& operator=(const CoarseSet&) = delete;

    ~CoarseSet() {
        while (head_) {
            Node* node = head_;
            head_ = node->next;
            delete node;
        }
    }

    bool add(int value) {
        Lock lock(&mutex_);
        Node*& link = linkTo(value);
        if (link && link->value == value) return false;
        link = new Node {value, link};
        return true;
    }

    bool remove(int value) {
        Lock lock(&mutex_, true);
        Node*& link = linkTo(value);
        if (!link || link->value != value) return false;
        Node* removed = link;
        link = removed->next;
        delete removed;
        return true;
    }

    bool contains(int value) {
        Lock lock(&mutex_, true);
        const Node* node = linkTo(value);
        return node && node->value == value;
    }

    bool empty() {
        Lock lock(&mutex_, true);
        return head_ == nullptr;
    }

private:
    struct Node {
        int value;
        Node* next;
    };

    Node* head_ = nullptr;
    Mutex mutex_;

    Node*& linkTo(int value) {
        Node** link = &head_;
        while (*link && (*link)->value < value) link = &(*link)->next;
        return *link;
    }
};

class FineSet {
public:
    FineSet() = default;
    FineSet(const FineSet&) = delete;
    FineSet& operator=(const FineSet&) = delete;

    ~FineSet() {
        while (head_.next) {
            Node* node = head_.next;
            head_.next = node->next;
            delete node;
        }
    }

    bool add(int value) {
        auto cursor = find(value, false);
        if (cursor.current && cursor.current->value == value) return false;
        cursor.previous->next = new Node(value, cursor.current);
        return true;
    }

    bool remove(int value) {
        auto cursor = find(value, true);
        if (!cursor.current || cursor.current->value != value) return false;
        cursor.previous->next = cursor.current->next;

        // The predecessor remains locked. A new traversal cannot reach the removed node.
        cursor.currentLock.release();
        delete cursor.current;
        return true;
    }

    bool contains(int value) {
        const auto cursor = find(value, true);
        return cursor.current && cursor.current->value == value;
    }

    bool empty() {
        Lock lock(&head_.mutex, true);
        return head_.next == nullptr;
    }

private:
    struct Node {
        explicit Node(int value, Node* next = nullptr) : value(value), next(next) {}

        int value;
        Node* next;
        Mutex mutex;
    };

    struct Cursor {
        Node* previous;
        Node* current;
        Lock previousLock;
        Lock currentLock;
    };

    Node head_{0};

    Cursor find(int value, bool reader) {
        Lock headLock(&head_.mutex, reader);
        Node* first = head_.next;
        Cursor cursor {&head_, first, std::move(headLock), Lock(first ? &first->mutex : nullptr, reader)};

        while (cursor.current && cursor.current->value < value) {
            cursor.previousLock = std::move(cursor.currentLock);
            cursor.previous = cursor.current;
            cursor.current = cursor.previous->next;
            cursor.currentLock = Lock(cursor.current ? &cursor.current->mutex : nullptr, reader);
        }
        return cursor;
    }
};
