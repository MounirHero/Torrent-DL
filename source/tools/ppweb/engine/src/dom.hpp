// ppengine - the native DOM: one tree shared by the parser, the scripts (QuickJS bindings) and layout.
// Children are an intrusive doubly-linked list (O(1) insert / remove, what DOM mutations need). Nodes are
// reference counted: the parent holds one reference, a script wrapper holds another, so a node removed from the
// tree but still used by a script stays alive.
#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace ppe {

enum class NodeType : uint8_t { Document, DocumentType, DocumentFragment, Element, Text, Comment, ProcessingInstruction };
enum class NS : uint8_t { HTML, SVG, MathML, XLink, XML, XMLNS, None };
enum class QuirksMode : uint8_t { NoQuirks, LimitedQuirks, Quirks };

struct DomAttr { std::string name; std::string value; NS ns = NS::None; std::string prefix; };

class Document;
class Element;

class Node {
public:
    explicit Node(NodeType t) : type(t) {}
    virtual ~Node();
    const NodeType type;
    Node *parent = nullptr, *first_child = nullptr, *last_child = nullptr, *prev = nullptr, *next = nullptr;
    Document *owner = nullptr;
    void ref() { ++refs_; }
    void unref() { if (--refs_ == 0) delete this; }
    // tree mutation (the node is unlinked from any old parent first)
    void append_child(Node *c);
    void insert_before(Node *c, Node *ref);   // ref == nullptr: append
    void remove_child(Node *c);
    bool is_element() const { return type == NodeType::Element; }
    Element *as_element() { return is_element() ? reinterpret_cast<Element *>(this) : nullptr; }
    const Element *as_element() const { return is_element() ? reinterpret_cast<const Element *>(this) : nullptr; }
    // Text / Comment / ProcessingInstruction data; DocumentType name
    std::string data;
private:
    int refs_ = 0;   // a new node has none; its parent takes one (scripts / owners take theirs with ref())
};

class Element : public Node {
public:
    Element(std::string local, NS ns_) : Node(NodeType::Element), local_name(std::move(local)), ns(ns_) {}
    ~Element() override;
    std::string local_name;
    NS ns;
    std::vector<DomAttr> attrs;
    Node *template_content = nullptr;          // <template>: its DocumentFragment
    const std::string *attr(const std::string &n) const { for (auto &a : attrs) if (a.name == n && a.ns == NS::None) return &a.value; return nullptr; }
    bool has_attr(const std::string &n) const { return attr(n) != nullptr; }
    void set_attr(const std::string &n, const std::string &v) { for (auto &a : attrs) if (a.name == n && a.ns == NS::None) { a.value = v; return; } attrs.push_back({n, v, NS::None, ""}); }
    bool is(NS n, const char *local) const { return ns == n && local_name == local; }
    bool is_html(const char *local) const { return ns == NS::HTML && local_name == local; }
};

class Document : public Node {
public:
    Document() : Node(NodeType::Document) { owner = this; }
    QuirksMode quirks = QuirksMode::NoQuirks;
    // the doctype node's public / system ids (DocumentType keeps its name in data)
    Element *document_element() const { for (Node *n = first_child; n; n = n->next) if (n->is_element()) return reinterpret_cast<Element *>(n); return nullptr; }
    Element *create_element(const std::string &local, NS ns) { Element *e = new Element(local, ns); e->owner = this; return e; }
    Node *create_text(const std::string &d) { Node *n = new Node(NodeType::Text); n->data = d; n->owner = this; return n; }
    Node *create_comment(const std::string &d) { Node *n = new Node(NodeType::Comment); n->data = d; n->owner = this; return n; }
};

struct DocumentTypeNode : Node {
    DocumentTypeNode() : Node(NodeType::DocumentType) {}
    std::string public_id, system_id;
};

} // namespace ppe
