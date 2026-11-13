// ppengine - HTML tokenizer, WHATWG 13.2.5. Each case below is one state of the spec, in the spec's order.
#include "html_tokenizer.hpp"
#include "html_entities.inc"
#include <cstring>
#include <unordered_map>

namespace ppe {

static inline bool is_ws(int c) { return c == '\t' || c == '\n' || c == '\f' || c == ' '; }
static inline bool is_upper(int c) { return c >= 'A' && c <= 'Z'; }
static inline bool is_lower(int c) { return c >= 'a' && c <= 'z'; }
static inline bool is_alpha(int c) { return is_upper(c) || is_lower(c); }
static inline bool is_digit(int c) { return c >= '0' && c <= '9'; }
static inline bool is_hex(int c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static inline bool is_alnum(int c) { return is_alpha(c) || is_digit(c); }
static inline char lower(int c) { return static_cast<char>(is_upper(c) ? c + 32 : c); }
static const char *kRepl = "\xEF\xBF\xBD";   // U+FFFD

void append_utf8(std::string &s, unsigned long cp) {
    if (cp < 0x80) s += static_cast<char>(cp);
    else if (cp < 0x800) { s += static_cast<char>(0xC0 | (cp >> 6)); s += static_cast<char>(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { s += static_cast<char>(0xE0 | (cp >> 12)); s += static_cast<char>(0x80 | ((cp >> 6) & 63)); s += static_cast<char>(0x80 | (cp & 63)); }
    else { s += static_cast<char>(0xF0 | (cp >> 18)); s += static_cast<char>(0x80 | ((cp >> 12) & 63)); s += static_cast<char>(0x80 | ((cp >> 6) & 63)); s += static_cast<char>(0x80 | (cp & 63)); }
}

static const std::unordered_map<std::string, const char *> &named_refs() {
    static std::unordered_map<std::string, const char *> m;
    if (m.empty()) { m.reserve(kNamedRefCount * 2); for (unsigned i = 0; i < kNamedRefCount; ++i) m.emplace(kNamedRefs[i].name, kNamedRefs[i].utf8); }
    return m;
}

Tokenizer::Tokenizer(std::string input) {
    // input stream preprocessing: CR LF -> LF, lone CR -> LF
    in_.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\r') { in_ += '\n'; if (i + 1 < input.size() && input[i + 1] == '\n') ++i; }
        else in_ += input[i];
    }
}

void Tokenizer::flush_chars() {
    if (pending_chars_.empty()) return;
    Token t; t.type = Token::Character; t.data.swap(pending_chars_);
    out_.push_back(std::move(t));
}
void Tokenizer::emit(Token t) { flush_chars(); out_.push_back(std::move(t)); }
void Tokenizer::emit_current() {
    if (cur_.type == Token::StartTag) last_start_tag_ = cur_.name;
    if (cur_.type == Token::EndTag) { cur_.attrs.clear(); cur_.self_closing = false; }
    emit(std::move(cur_));
    cur_ = Token();
    attr_ = nullptr;
}
void Tokenizer::start_attr() {
    // a duplicate attribute name is dropped when the name is complete (see AttrName leave)
    cur_.attrs.push_back(Attr());
    attr_ = &cur_.attrs.back();
}
static bool last_attr_is_duplicate(const Token &t) {
    if (t.attrs.size() < 2) return false;
    const std::string &n = t.attrs.back().name;
    for (size_t i = 0; i + 1 < t.attrs.size(); ++i) if (t.attrs[i].name == n) return true;
    return false;
}
void Tokenizer::flush_temp_as_char_ref() {
    if (consumed_as_attr()) { if (attr_) attr_->value += temp_; }
    else emit_chars(temp_);
}

bool Tokenizer::next(Token &out) {
    while (out_.empty()) {
        if (eof_emitted_) return false;
        step();
    }
    out = std::move(out_.front());
    out_.pop_front();
    return true;
}

void Tokenizer::step() {
    int c;
    switch (state_) {
    case Data:
        c = consume();
        if (c == '&') { return_state_ = Data; state_ = CharRef; }
        else if (c == '<') state_ = TagOpen;
        else if (c == 0) emit_char(0);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case RCDATA:
        c = consume();
        if (c == '&') { return_state_ = RCDATA; state_ = CharRef; }
        else if (c == '<') state_ = RCDATALessThan;
        else if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case RAWTEXT:
        c = consume();
        if (c == '<') state_ = RAWTEXTLessThan;
        else if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case ScriptData:
        c = consume();
        if (c == '<') state_ = ScriptDataLessThan;
        else if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case PLAINTEXT:
        c = consume();
        if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case TagOpen:
        c = consume();
        if (c == '!') state_ = MarkupDeclarationOpen;
        else if (c == '/') state_ = EndTagOpen;
        else if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::StartTag; reconsume(); state_ = TagName; }
        else if (c == '?') { temp_.clear(); state_ = PIOpen; }
        else if (c == -1) { emit_char('<'); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { emit_char('<'); reconsume(); state_ = Data; }
        break;
    case EndTagOpen:
        c = consume();
        if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::EndTag; reconsume(); state_ = TagName; }
        else if (c == '>') state_ = Data;
        else if (c == -1) { emit_chars("</"); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { cur_ = Token(); cur_.type = Token::Comment; reconsume(); state_ = BogusComment; }
        break;
    case TagName:
        c = consume();
        if (is_ws(c)) state_ = BeforeAttrName;
        else if (c == '/') state_ = SelfClosingStartTag;
        else if (c == '>') { state_ = Data; emit_current(); }
        else if (c == 0) cur_.name += kRepl;
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else cur_.name += lower(c);
        break;
    case RCDATALessThan:
        c = consume();
        if (c == '/') { temp_.clear(); state_ = RCDATAEndTagOpen; }
        else { emit_char('<'); reconsume(); state_ = RCDATA; }
        break;
    case RCDATAEndTagOpen:
        c = consume();
        if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::EndTag; reconsume(); state_ = RCDATAEndTagName; }
        else { emit_chars("</"); reconsume(); state_ = RCDATA; }
        break;
    case RCDATAEndTagName:
    case RAWTEXTEndTagName:
    case ScriptDataEndTagName:
    case ScriptDataEscapedEndTagName: {
        const State back = state_ == RCDATAEndTagName ? RCDATA : state_ == RAWTEXTEndTagName ? RAWTEXT
                         : state_ == ScriptDataEndTagName ? ScriptData : ScriptDataEscaped;
        c = consume();
        if (is_ws(c) && appropriate_end_tag()) { state_ = BeforeAttrName; break; }
        if (c == '/' && appropriate_end_tag()) { state_ = SelfClosingStartTag; break; }
        if (c == '>' && appropriate_end_tag()) { state_ = Data; emit_current(); break; }
        if (is_alpha(c)) { cur_.name += lower(c); temp_ += static_cast<char>(c); break; }
        emit_chars("</"); emit_chars(temp_); reconsume(); state_ = back; cur_ = Token();
        break;
    }
    case RAWTEXTLessThan:
        c = consume();
        if (c == '/') { temp_.clear(); state_ = RAWTEXTEndTagOpen; }
        else { emit_char('<'); reconsume(); state_ = RAWTEXT; }
        break;
    case RAWTEXTEndTagOpen:
        c = consume();
        if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::EndTag; reconsume(); state_ = RAWTEXTEndTagName; }
        else { emit_chars("</"); reconsume(); state_ = RAWTEXT; }
        break;
    case ScriptDataLessThan:
        c = consume();
        if (c == '/') { temp_.clear(); state_ = ScriptDataEndTagOpen; }
        else if (c == '!') { state_ = ScriptDataEscapeStart; emit_chars("<!"); }
        else { emit_char('<'); reconsume(); state_ = ScriptData; }
        break;
    case ScriptDataEndTagOpen:
        c = consume();
        if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::EndTag; reconsume(); state_ = ScriptDataEndTagName; }
        else { emit_chars("</"); reconsume(); state_ = ScriptData; }
        break;
    case ScriptDataEscapeStart:
        c = consume();
        if (c == '-') { state_ = ScriptDataEscapeStartDash; emit_char('-'); }
        else { reconsume(); state_ = ScriptData; }
        break;
    case ScriptDataEscapeStartDash:
        c = consume();
        if (c == '-') { state_ = ScriptDataEscapedDashDash; emit_char('-'); }
        else { reconsume(); state_ = ScriptData; }
        break;
    case ScriptDataEscaped:
        c = consume();
        if (c == '-') { state_ = ScriptDataEscapedDash; emit_char('-'); }
        else if (c == '<') state_ = ScriptDataEscapedLessThan;
        else if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case ScriptDataEscapedDash:
        c = consume();
        if (c == '-') { state_ = ScriptDataEscapedDashDash; emit_char('-'); }
        else if (c == '<') state_ = ScriptDataEscapedLessThan;
        else if (c == 0) { state_ = ScriptDataEscaped; emit_chars(kRepl); }
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { state_ = ScriptDataEscaped; emit_char(c); }
        break;
    case ScriptDataEscapedDashDash:
        c = consume();
        if (c == '-') emit_char('-');
        else if (c == '<') state_ = ScriptDataEscapedLessThan;
        else if (c == '>') { state_ = ScriptData; emit_char('>'); }
        else if (c == 0) { state_ = ScriptDataEscaped; emit_chars(kRepl); }
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { state_ = ScriptDataEscaped; emit_char(c); }
        break;
    case ScriptDataEscapedLessThan:
        c = consume();
        if (c == '/') { temp_.clear(); state_ = ScriptDataEscapedEndTagOpen; }
        else if (is_alpha(c)) { temp_.clear(); emit_char('<'); reconsume(); state_ = ScriptDataDoubleEscapeStart; }
        else { emit_char('<'); reconsume(); state_ = ScriptDataEscaped; }
        break;
    case ScriptDataEscapedEndTagOpen:
        c = consume();
        if (is_alpha(c)) { cur_ = Token(); cur_.type = Token::EndTag; reconsume(); state_ = ScriptDataEscapedEndTagName; }
        else { emit_chars("</"); reconsume(); state_ = ScriptDataEscaped; }
        break;
    case ScriptDataDoubleEscapeStart:
        c = consume();
        if (is_ws(c) || c == '/' || c == '>') { state_ = temp_ == "script" ? ScriptDataDoubleEscaped : ScriptDataEscaped; emit_char(c); }
        else if (is_alpha(c)) { temp_ += lower(c); emit_char(c); }
        else { reconsume(); state_ = ScriptDataEscaped; }
        break;
    case ScriptDataDoubleEscaped:
        c = consume();
        if (c == '-') { state_ = ScriptDataDoubleEscapedDash; emit_char('-'); }
        else if (c == '<') { state_ = ScriptDataDoubleEscapedLessThan; emit_char('<'); }
        else if (c == 0) emit_chars(kRepl);
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else emit_char(c);
        break;
    case ScriptDataDoubleEscapedDash:
        c = consume();
        if (c == '-') { state_ = ScriptDataDoubleEscapedDashDash; emit_char('-'); }
        else if (c == '<') { state_ = ScriptDataDoubleEscapedLessThan; emit_char('<'); }
        else if (c == 0) { state_ = ScriptDataDoubleEscaped; emit_chars(kRepl); }
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { state_ = ScriptDataDoubleEscaped; emit_char(c); }
        break;
    case ScriptDataDoubleEscapedDashDash:
        c = consume();
        if (c == '-') emit_char('-');
        else if (c == '<') { state_ = ScriptDataDoubleEscapedLessThan; emit_char('<'); }
        else if (c == '>') { state_ = ScriptData; emit_char('>'); }
        else if (c == 0) { state_ = ScriptDataDoubleEscaped; emit_chars(kRepl); }
        else if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; }
        else { state_ = ScriptDataDoubleEscaped; emit_char(c); }
        break;
    case ScriptDataDoubleEscapedLessThan:
        c = consume();
        if (c == '/') { temp_.clear(); state_ = ScriptDataDoubleEscapeEnd; emit_char('/'); }
        else { reconsume(); state_ = ScriptDataDoubleEscaped; }
        break;
    case ScriptDataDoubleEscapeEnd:
        c = consume();
        if (is_ws(c) || c == '/' || c == '>') { state_ = temp_ == "script" ? ScriptDataEscaped : ScriptDataDoubleEscaped; emit_char(c); }
        else if (is_alpha(c)) { temp_ += lower(c); emit_char(c); }
        else { reconsume(); state_ = ScriptDataDoubleEscaped; }
        break;
    case BeforeAttrName:
        c = consume();
        if (is_ws(c)) break;
        if (c == '/' || c == '>' || c == -1) { reconsume(); state_ = AfterAttrName; break; }
        if (c == '=') { start_attr(); attr_->name += '='; state_ = AttrName; break; }
        start_attr(); reconsume(); state_ = AttrName;
        break;
    case AttrName:
        c = consume();
        if (is_ws(c) || c == '/' || c == '>' || c == -1 || c == '=') {
            // the name is complete: a duplicate of an earlier attribute is removed, its value (if any) is discarded
            if (last_attr_is_duplicate(cur_)) { dup_scratch_ = Attr(); dup_scratch_.name = cur_.attrs.back().name; cur_.attrs.pop_back(); attr_ = &dup_scratch_; }
            if (c == '=') { state_ = BeforeAttrValue; break; }
            reconsume(); state_ = AfterAttrName; break;
        }
        if (c == 0) { attr_->name += kRepl; break; }
        attr_->name += lower(c);
        break;
    case AfterAttrName:
        c = consume();
        if (is_ws(c)) break;
        if (c == '/') { state_ = SelfClosingStartTag; break; }
        if (c == '=') { state_ = BeforeAttrValue; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        start_attr(); reconsume(); state_ = AttrName;
        break;
    case BeforeAttrValue:
        c = consume();
        if (is_ws(c)) break;
        if (c == '"') { state_ = AttrValueDQ; break; }
        if (c == '\'') { state_ = AttrValueSQ; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        reconsume(); state_ = AttrValueUnquoted;
        break;
    case AttrValueDQ:
    case AttrValueSQ: {
        const int q = state_ == AttrValueDQ ? '"' : '\'';
        c = consume();
        if (c == q) { state_ = AfterAttrValueQuoted; break; }
        if (c == '&') { return_state_ = state_; state_ = CharRef; break; }
        if (c == 0) { attr_->value += kRepl; break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        attr_->value += static_cast<char>(c);
        break;
    }
    case AttrValueUnquoted:
        c = consume();
        if (is_ws(c)) { state_ = BeforeAttrName; break; }
        if (c == '&') { return_state_ = AttrValueUnquoted; state_ = CharRef; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == 0) { attr_->value += kRepl; break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        attr_->value += static_cast<char>(c);
        break;
    case AfterAttrValueQuoted:
        c = consume();
        if (is_ws(c)) { state_ = BeforeAttrName; break; }
        if (c == '/') { state_ = SelfClosingStartTag; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        reconsume(); state_ = BeforeAttrName;
        break;
    case SelfClosingStartTag:
        c = consume();
        if (c == '>') { cur_.self_closing = true; state_ = Data; emit_current(); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        reconsume(); state_ = BeforeAttrName;
        break;
    case BogusComment:
        c = consume();
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        if (c == 0) { cur_.data += kRepl; break; }
        cur_.data += static_cast<char>(c);
        break;
    case MarkupDeclarationOpen:
        if (in_.compare(pos_, 2, "--") == 0) { pos_ += 2; cur_ = Token(); cur_.type = Token::Comment; state_ = CommentStart; break; }
        if (in_.size() - pos_ >= 7 && strncasecmp(in_.c_str() + pos_, "doctype", 7) == 0) { pos_ += 7; state_ = DOCTYPE; break; }
        if (in_.compare(pos_, 7, "[CDATA[") == 0) {
            pos_ += 7;
            if (allow_cdata_) { state_ = CDATASection; break; }
            cur_ = Token(); cur_.type = Token::Comment; cur_.data = "[CDATA["; state_ = BogusComment; break;
        }
        cur_ = Token(); cur_.type = Token::Comment; state_ = BogusComment;
        break;
    case CommentStart:
        c = consume();
        if (c == '-') { state_ = CommentStartDash; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        reconsume(); state_ = CommentState;
        break;
    case CommentStartDash:
        c = consume();
        if (c == '-') { state_ = CommentEnd; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += '-'; reconsume(); state_ = CommentState;
        break;
    case CommentState:
        c = consume();
        if (c == '<') { cur_.data += '<'; state_ = CommentLessThan; break; }
        if (c == '-') { state_ = CommentEndDash; break; }
        if (c == 0) { cur_.data += kRepl; break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += static_cast<char>(c);
        break;
    case CommentLessThan:
        c = consume();
        if (c == '!') { cur_.data += '!'; state_ = CommentLessThanBang; break; }
        if (c == '<') { cur_.data += '<'; break; }
        reconsume(); state_ = CommentState;
        break;
    case CommentLessThanBang:
        c = consume();
        if (c == '-') { state_ = CommentLessThanBangDash; break; }
        reconsume(); state_ = CommentState;
        break;
    case CommentLessThanBangDash:
        c = consume();
        if (c == '-') { state_ = CommentLessThanBangDashDash; break; }
        reconsume(); state_ = CommentEndDash;
        break;
    case CommentLessThanBangDashDash:
        c = consume();
        reconsume(); state_ = CommentEnd;   // '>' or EOF expected; otherwise a nested-comment parse error, same state
        break;
    case CommentEndDash:
        c = consume();
        if (c == '-') { state_ = CommentEnd; break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += '-'; reconsume(); state_ = CommentState;
        break;
    case CommentEnd:
        c = consume();
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == '!') { state_ = CommentEndBang; break; }
        if (c == '-') { cur_.data += '-'; break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += "--"; reconsume(); state_ = CommentState;
        break;
    case CommentEndBang:
        c = consume();
        if (c == '-') { cur_.data += "--!"; state_ = CommentEndDash; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += "--!"; reconsume(); state_ = CommentState;
        break;
    case DOCTYPE:
        c = consume();
        if (is_ws(c)) { state_ = BeforeDOCTYPEName; break; }
        if (c == '>') { reconsume(); state_ = BeforeDOCTYPEName; break; }
        if (c == -1) { cur_ = Token(); cur_.type = Token::Doctype; cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        reconsume(); state_ = BeforeDOCTYPEName;
        break;
    case BeforeDOCTYPEName:
        c = consume();
        if (is_ws(c)) break;
        cur_ = Token(); cur_.type = Token::Doctype;
        if (c == '>') { cur_.force_quirks = true; state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.name_missing = false;
        if (c == 0) cur_.name += kRepl; else cur_.name += lower(c);
        state_ = DOCTYPEName;
        break;
    case DOCTYPEName:
        c = consume();
        if (is_ws(c)) { state_ = AfterDOCTYPEName; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == 0) { cur_.name += kRepl; break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.name += lower(c);
        break;
    case AfterDOCTYPEName:
        c = consume();
        if (is_ws(c)) break;
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        reconsume();
        if (in_.size() - pos_ >= 6 && strncasecmp(in_.c_str() + pos_, "public", 6) == 0) { pos_ += 6; state_ = AfterDOCTYPEPublicKeyword; break; }
        if (in_.size() - pos_ >= 6 && strncasecmp(in_.c_str() + pos_, "system", 6) == 0) { pos_ += 6; state_ = AfterDOCTYPESystemKeyword; break; }
        cur_.force_quirks = true; consume(); state_ = BogusDOCTYPE;
        break;
    case AfterDOCTYPEPublicKeyword:
    case AfterDOCTYPESystemKeyword: {
        const bool pub = state_ == AfterDOCTYPEPublicKeyword;
        c = consume();
        if (is_ws(c)) { state_ = pub ? BeforeDOCTYPEPublicId : BeforeDOCTYPESystemId; break; }
        if (c == '"' || c == '\'') {
            if (pub) { cur_.public_missing = false; cur_.public_id.clear(); state_ = c == '"' ? DOCTYPEPublicIdDQ : DOCTYPEPublicIdSQ; }
            else { cur_.system_missing = false; cur_.system_id.clear(); state_ = c == '"' ? DOCTYPESystemIdDQ : DOCTYPESystemIdSQ; }
            break;
        }
        if (c == '>') { cur_.force_quirks = true; state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.force_quirks = true; reconsume(); state_ = BogusDOCTYPE;
        break;
    }
    case BeforeDOCTYPEPublicId:
    case BeforeDOCTYPESystemId: {
        const bool pub = state_ == BeforeDOCTYPEPublicId;
        c = consume();
        if (is_ws(c)) break;
        if (c == '"' || c == '\'') {
            if (pub) { cur_.public_missing = false; cur_.public_id.clear(); state_ = c == '"' ? DOCTYPEPublicIdDQ : DOCTYPEPublicIdSQ; }
            else { cur_.system_missing = false; cur_.system_id.clear(); state_ = c == '"' ? DOCTYPESystemIdDQ : DOCTYPESystemIdSQ; }
            break;
        }
        if (c == '>') { cur_.force_quirks = true; state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.force_quirks = true; reconsume(); state_ = BogusDOCTYPE;
        break;
    }
    case DOCTYPEPublicIdDQ:
    case DOCTYPEPublicIdSQ:
    case DOCTYPESystemIdDQ:
    case DOCTYPESystemIdSQ: {
        const bool pub = state_ == DOCTYPEPublicIdDQ || state_ == DOCTYPEPublicIdSQ;
        const int q = (state_ == DOCTYPEPublicIdDQ || state_ == DOCTYPESystemIdDQ) ? '"' : '\'';
        std::string &id = pub ? cur_.public_id : cur_.system_id;
        c = consume();
        if (c == q) { state_ = pub ? AfterDOCTYPEPublicId : AfterDOCTYPESystemId; break; }
        if (c == 0) { id += kRepl; break; }
        if (c == '>') { cur_.force_quirks = true; state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        id += static_cast<char>(c);
        break;
    }
    case AfterDOCTYPEPublicId:
        c = consume();
        if (is_ws(c)) { state_ = BetweenDOCTYPEPublicAndSystem; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == '"' || c == '\'') { cur_.system_missing = false; cur_.system_id.clear(); state_ = c == '"' ? DOCTYPESystemIdDQ : DOCTYPESystemIdSQ; break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.force_quirks = true; reconsume(); state_ = BogusDOCTYPE;
        break;
    case BetweenDOCTYPEPublicAndSystem:
        c = consume();
        if (is_ws(c)) break;
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == '"' || c == '\'') { cur_.system_missing = false; cur_.system_id.clear(); state_ = c == '"' ? DOCTYPESystemIdDQ : DOCTYPESystemIdSQ; break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.force_quirks = true; reconsume(); state_ = BogusDOCTYPE;
        break;
    case AfterDOCTYPESystemId:
        c = consume();
        if (is_ws(c)) break;
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { cur_.force_quirks = true; emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        reconsume(); state_ = BogusDOCTYPE;   // not force-quirks
        break;
    case BogusDOCTYPE:
        c = consume();
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { emit_current(); Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        break;
    case CDATASection:
        c = consume();
        if (c == ']') { state_ = CDATASectionBracket; break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        emit_char(c);
        break;
    case CDATASectionBracket:
        c = consume();
        if (c == ']') { state_ = CDATASectionEnd; break; }
        emit_char(']'); reconsume(); state_ = CDATASection;
        break;
    case CDATASectionEnd:
        c = consume();
        if (c == ']') { emit_char(']'); break; }
        if (c == '>') { state_ = Data; break; }
        emit_chars("]]"); reconsume(); state_ = CDATASection;
        break;
    // ---- character references (13.2.5.72 - 13.2.5.80)
    case CharRef:
        temp_ = "&";
        c = consume();
        if (is_alnum(c)) { reconsume(); state_ = NamedCharRef; break; }
        if (c == '#') { temp_ += '#'; state_ = NumericCharRef; break; }
        flush_temp_as_char_ref(); reconsume(); state_ = return_state_;
        break;
    case NamedCharRef: {
        // the longest name in the table that matches the input here (names are at most 32 characters)
        const auto &m = named_refs();
        size_t best = 0; const char *val = nullptr;
        for (size_t len = 1; len <= 32 && pos_ + len <= in_.size(); ++len) {
            auto it = m.find(in_.substr(pos_, len));
            if (it != m.end()) { best = len; val = it->second; }
        }
        if (val) {
            const std::string matched = in_.substr(pos_, best);
            pos_ += best;
            const int nextc = peek();
            if (consumed_as_attr() && matched.back() != ';' && (nextc == '=' || is_alnum(nextc))) {
                temp_ += matched; flush_temp_as_char_ref(); state_ = return_state_; break;   // historical: left as is
            }
            temp_ = val; flush_temp_as_char_ref(); state_ = return_state_;
        } else { flush_temp_as_char_ref(); state_ = AmbiguousAmpersand; }
        break;
    }
    case AmbiguousAmpersand:
        c = consume();
        if (is_alnum(c)) { if (consumed_as_attr()) attr_->value += static_cast<char>(c); else emit_char(c); break; }
        reconsume(); state_ = return_state_;
        break;
    case NumericCharRef:
        char_ref_code_ = 0;
        c = consume();
        if (c == 'x' || c == 'X') { temp_ += static_cast<char>(c); state_ = HexCharRefStart; break; }
        reconsume(); state_ = DecimalCharRefStart;
        break;
    case HexCharRefStart:
        c = consume();
        if (is_hex(c)) { reconsume(); state_ = HexCharRef; break; }
        flush_temp_as_char_ref(); reconsume(); state_ = return_state_;
        break;
    case DecimalCharRefStart:
        c = consume();
        if (is_digit(c)) { reconsume(); state_ = DecimalCharRef; break; }
        flush_temp_as_char_ref(); reconsume(); state_ = return_state_;
        break;
    case HexCharRef:
        c = consume();
        if (is_hex(c)) { const int d = is_digit(c) ? c - '0' : (lower(c) - 'a' + 10); if (char_ref_code_ <= 0x10FFFF) char_ref_code_ = char_ref_code_ * 16 + d; break; }
        if (c == ';') { state_ = NumericCharRefEnd; break; }
        reconsume(); state_ = NumericCharRefEnd;
        break;
    case DecimalCharRef:
        c = consume();
        if (is_digit(c)) { if (char_ref_code_ <= 0x10FFFF) char_ref_code_ = char_ref_code_ * 10 + (c - '0'); break; }
        if (c == ';') { state_ = NumericCharRefEnd; break; }
        reconsume(); state_ = NumericCharRefEnd;
        break;
    case NumericCharRefEnd: {
        unsigned long cp = char_ref_code_;
        static const unsigned short kWin1252[32] = {0x20AC,0x0081,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,0x02C6,0x2030,0x0160,0x2039,0x0152,0x008D,0x017D,0x008F,
                                                    0x0090,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x02DC,0x2122,0x0161,0x203A,0x0153,0x009D,0x017E,0x0178};
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
        else if (cp >= 0x80 && cp <= 0x9F) cp = kWin1252[cp - 0x80];
        temp_.clear(); append_utf8(temp_, cp);
        flush_temp_as_char_ref(); state_ = return_state_;
        break;
    }
    // ---- processing instructions (WHATWG 13.2.5: processing instruction open / target / after target / data /
    // questionable states). "Convert the temporary buffer to a comment": a comment "?" + the buffer.
    case PIOpen:
        c = consume();
        if (is_alpha(c) || c == '_') { reconsume(); state_ = PITarget; break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_ = Token(); cur_.type = Token::Comment; cur_.data = "?" + temp_; reconsume(); state_ = BogusComment;
        break;
    case PITarget:
        c = consume();
        if (is_ws(c) || c == '?' || c == '>') {
            if (strcasecmp(temp_.c_str(), "xml") == 0 || strcasecmp(temp_.c_str(), "xml-stylesheet") == 0) {
                cur_ = Token(); cur_.type = Token::Comment; cur_.data = "?" + temp_; reconsume(); state_ = BogusComment; break;
            }
            cur_ = Token(); cur_.type = Token::ProcessingInstruction; cur_.name = temp_; reconsume(); state_ = PIBeforeData; break;
        }
        if (is_alnum(c) || c == '-' || c == '_') { temp_ += static_cast<char>(c); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_ = Token(); cur_.type = Token::Comment; cur_.data = "?" + temp_; reconsume(); state_ = BogusComment;
        break;
    case PIBeforeData:   // "after processing instruction target"
        c = consume();
        if (is_ws(c)) break;
        reconsume(); state_ = PIData;
        break;
    case PIData:
        c = consume();
        if (c == '?') { state_ = PIQuestion; break; }
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += static_cast<char>(c);
        break;
    case PIQuestion:     // "processing instruction questionable"
        c = consume();
        if (c == '>') { state_ = Data; emit_current(); break; }
        if (c == -1) { Token t; t.type = Token::EndOfFile; emit(t); eof_emitted_ = true; break; }
        cur_.data += '?'; reconsume(); state_ = PIData;
        break;
    }
}

} // namespace ppe
