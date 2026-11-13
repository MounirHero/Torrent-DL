// ppengine - HTML tokenizer (WHATWG HTML Living Standard, 13.2.5 "Tokenization"), every state of the spec.
// Input is UTF-8; the tokenizer works on bytes (every state decision is on ASCII; other bytes are "anything else").
#pragma once
#include <string>
#include <vector>
#include <deque>

namespace ppe {

struct Attr { std::string name, value; };

struct Token {
    enum Type { Doctype, StartTag, EndTag, Comment, Character, ProcessingInstruction, EndOfFile } type = EndOfFile;
    std::string name;                 // tag name / doctype name
    std::vector<Attr> attrs;
    bool self_closing = false;
    std::string data;                 // comment text / characters
    // DOCTYPE
    bool name_missing = true, public_missing = true, system_missing = true, force_quirks = false;
    std::string public_id, system_id;
};

class Tokenizer {
public:
    enum State {
        Data, RCDATA, RAWTEXT, ScriptData, PLAINTEXT, TagOpen, EndTagOpen, TagName,
        RCDATALessThan, RCDATAEndTagOpen, RCDATAEndTagName, RAWTEXTLessThan, RAWTEXTEndTagOpen, RAWTEXTEndTagName,
        ScriptDataLessThan, ScriptDataEndTagOpen, ScriptDataEndTagName, ScriptDataEscapeStart, ScriptDataEscapeStartDash,
        ScriptDataEscaped, ScriptDataEscapedDash, ScriptDataEscapedDashDash, ScriptDataEscapedLessThan,
        ScriptDataEscapedEndTagOpen, ScriptDataEscapedEndTagName, ScriptDataDoubleEscapeStart, ScriptDataDoubleEscaped,
        ScriptDataDoubleEscapedDash, ScriptDataDoubleEscapedDashDash, ScriptDataDoubleEscapedLessThan, ScriptDataDoubleEscapeEnd,
        BeforeAttrName, AttrName, AfterAttrName, BeforeAttrValue, AttrValueDQ, AttrValueSQ, AttrValueUnquoted,
        AfterAttrValueQuoted, SelfClosingStartTag, BogusComment, MarkupDeclarationOpen, CommentStart, CommentStartDash,
        CommentState, CommentLessThan, CommentLessThanBang, CommentLessThanBangDash, CommentLessThanBangDashDash,
        CommentEndDash, CommentEnd, CommentEndBang, DOCTYPE, BeforeDOCTYPEName, DOCTYPEName, AfterDOCTYPEName,
        AfterDOCTYPEPublicKeyword, BeforeDOCTYPEPublicId, DOCTYPEPublicIdDQ, DOCTYPEPublicIdSQ, AfterDOCTYPEPublicId,
        BetweenDOCTYPEPublicAndSystem, AfterDOCTYPESystemKeyword, BeforeDOCTYPESystemId, DOCTYPESystemIdDQ,
        DOCTYPESystemIdSQ, AfterDOCTYPESystemId, BogusDOCTYPE, CDATASection, CDATASectionBracket, CDATASectionEnd,
        CharRef, NamedCharRef, AmbiguousAmpersand, NumericCharRef, HexCharRefStart, DecimalCharRefStart, HexCharRef,
        DecimalCharRef, NumericCharRefEnd,
        PIOpen, PITarget, PIBeforeData, PIData, PIQuestion   // processing instructions (WHATWG 2025)
    };
    explicit Tokenizer(std::string input);
    bool next(Token &out);                        // false after EndOfFile has been returned
    void set_state(State s) { state_ = s; }
    void set_last_start_tag(const std::string &t) { last_start_tag_ = t; }
    void set_allow_cdata(bool b) { allow_cdata_ = b; } // the tree builder: adjusted current node is foreign content
private:
    std::string in_;
    size_t pos_ = 0;
    State state_ = Data, return_state_ = Data;
    bool allow_cdata_ = false, eof_emitted_ = false;
    std::deque<Token> out_;
    std::string pending_chars_;
    Token cur_;                                   // the tag / comment / doctype being built
    Attr *attr_ = nullptr;
    Attr dup_scratch_;                            // a duplicate attribute's value goes here and is dropped
    std::string temp_, last_start_tag_;
    unsigned long char_ref_code_ = 0;
    int peek(size_t k = 0) const { return pos_ + k < in_.size() ? static_cast<unsigned char>(in_[pos_ + k]) : -1; }
    // EOF is consumed like a character (pos_ moves past the end), so reconsuming it is always exact
    int consume() { const int c = pos_ < in_.size() ? static_cast<unsigned char>(in_[pos_]) : -1; ++pos_; return c; }
    void reconsume() { --pos_; }
    void emit_char(int c) { pending_chars_ += static_cast<char>(c); }
    void emit_chars(const std::string &s) { pending_chars_ += s; }
    void flush_chars();
    void emit(Token t);
    void emit_current();
    bool appropriate_end_tag() const { return cur_.type == Token::EndTag && cur_.name == last_start_tag_; }
    void start_attr();
    bool consumed_as_attr() const { return return_state_ == AttrValueDQ || return_state_ == AttrValueSQ || return_state_ == AttrValueUnquoted; }
    void flush_temp_as_char_ref();
    void step();
};

void append_utf8(std::string &s, unsigned long cp);

} // namespace ppe
