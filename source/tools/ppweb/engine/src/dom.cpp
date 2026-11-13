#include "dom.hpp"
namespace ppe {
Node::~Node() {
    Node *c = first_child;
    while (c) { Node *n = c->next; c->parent = nullptr; c->prev = c->next = nullptr; c->unref(); c = n; }
}
Element::~Element() { if (template_content) template_content->unref(); }
void Node::append_child(Node *c) { insert_before(c, nullptr); }
void Node::insert_before(Node *c, Node *ref) {
    c->ref();                                   // held through the move; it becomes the new parent's reference
    if (c->parent) c->parent->remove_child(c);  // drops the old parent's reference (never the last: we hold one)
    c->parent = this;
    if (!ref) { c->prev = last_child; c->next = nullptr; if (last_child) last_child->next = c; else first_child = c; last_child = c; }
    else { c->next = ref; c->prev = ref->prev; if (ref->prev) ref->prev->next = c; else first_child = c; ref->prev = c; }
}
void Node::remove_child(Node *c) {
    if (c->parent != this) return;
    if (c->prev) c->prev->next = c->next; else first_child = c->next;
    if (c->next) c->next->prev = c->prev; else last_child = c->prev;
    c->parent = nullptr; c->prev = c->next = nullptr;
    c->unref();
}
} // namespace ppe
