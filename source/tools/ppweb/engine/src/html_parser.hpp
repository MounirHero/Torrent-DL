// ppengine - HTML tree construction (WHATWG HTML Living Standard 13.2.6), all insertion modes, the adoption agency,
// foster parenting, foreign content (SVG / MathML) and the fragment parsing algorithm (innerHTML).
#pragma once
#include "dom.hpp"
#include "html_tokenizer.hpp"
#include <memory>

namespace ppe {

struct ProcessingInstructionNode : Node {
    ProcessingInstructionNode() : Node(NodeType::ProcessingInstruction) {}
    std::string target;   // data (Node::data) holds the instruction's data
};

class TreeBuilder {
public:
    TreeBuilder(Document *doc, bool scripting) : doc_(doc), scripting_(scripting) {}
    void parse(const std::string &html);                              // a whole document into doc
    // innerHTML: parses html as the children of context; the nodes end up under the html element of doc
    // (the caller moves them). context is not modified.
    Element *parse_fragment(const std::string &html, const std::string &context_local, NS context_ns);
private:
    enum Mode { Initial, BeforeHtml, BeforeHead, InHead, InHeadNoscript, AfterHead, InBody, TextMode, InTable,
                InTableText, InCaption, InColumnGroup, InTableBody, InRow, InCell, InTemplate, AfterBody, InFrameset,
                AfterFrameset, AfterAfterBody, AfterAfterFrameset };
    struct Loc { Node *parent; Node *before; };
    struct Fmt { Element *el; Token tok; };   // el == nullptr: a marker

    Document *doc_;
    bool scripting_;
    std::unique_ptr<Tokenizer> tok_;
    Mode mode_ = Initial, orig_mode_ = Initial;
    std::vector<Mode> tmpl_modes_;
    std::vector<Element *> open_;
    std::vector<Fmt> afe_;
    Element *head_ = nullptr, *form_ = nullptr, *context_ = nullptr;
    bool frameset_ok_ = true, foster_ = false, skip_lf_ = false, stopped_ = false;
    std::string pending_table_chars_;
    bool pending_table_nonws_ = false;

    void run();
    void process(Token &t);
    void html_rules(Mode m, Token &t);
    void foreign_rules(Token &t);
    // the modes
    void m_initial(Token &t); void m_before_html(Token &t); void m_before_head(Token &t); void m_in_head(Token &t);
    void m_in_head_noscript(Token &t); void m_after_head(Token &t); void m_in_body(Token &t); void m_text(Token &t);
    void m_in_table(Token &t); void m_in_table_text(Token &t); void m_in_caption(Token &t); void m_in_column_group(Token &t);
    void m_in_table_body(Token &t); void m_in_row(Token &t); void m_in_cell(Token &t); void m_in_template(Token &t);
    void m_after_body(Token &t); void m_in_frameset(Token &t); void m_after_frameset(Token &t);
    void m_after_after_body(Token &t); void m_after_after_frameset(Token &t);
    void in_body_any_other_end_tag(Token &t);
    // helpers
    Element *current() const { return open_.empty() ? nullptr : open_.back(); }
    Element *adjusted_current() const { return (context_ && open_.size() == 1) ? context_ : current(); }
    Loc appropriate_place(Node *override_target = nullptr);
    Element *create_element(const Token &t, NS ns);
    Element *insert_element(const Token &t, NS ns = NS::HTML);
    Element *insert_html(const char *name);   // a start tag with no attributes
    void insert_characters(const std::string &s);
    void insert_comment(const Token &t, Node *where = nullptr);
    void insert_pi(const Token &t, Node *where = nullptr);
    void insert_node_at(Node *n, Loc l);
    bool in_scope(const char *name, int kind) const;          // kind 0 default, 1 list item, 2 button, 3 table
    bool element_in_scope(const Element *e) const;
    bool has_open(const char *name) const;
    bool parsing_template_contents() const { return has_open("template") || (context_ && context_->is_html("template")); }
    bool has_open_element(const Element *e) const;
    void pop_until(const char *name);
    void pop_until_one_of(const char *const *names);
    void remove_from_stack(const Element *e);
    void generate_implied_end_tags(const char *except = nullptr);
    void generate_implied_end_tags_thoroughly();
    void close_p();
    void reconstruct_afe();
    void push_afe(Element *e, const Token &t);
    void clear_afe_to_marker();
    int afe_index(const Element *e) const;
    void adoption_agency(Token &t, bool &fallthrough_any_other);
    void reset_insertion_mode();
    void clear_stack_to_table_context();
    void clear_stack_to_table_body_context();
    void clear_stack_to_table_row_context();
    void close_cell();
    void generic_raw_text(Token &t, Tokenizer::State st);
    void stop_parsing() { stopped_ = true; }
    void pop_node();
    void option_popped(Element *option);
    bool is_special(const Element *e) const;
    bool is_mathml_text_ip(const Element *e) const;
    bool is_html_ip(const Element *e) const;
};

// html5lib tree-test serialization of a node's children (used by the tests and for debugging)
std::string serialize_tree(const Node *n, int depth = 0);

} // namespace ppe
