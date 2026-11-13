// reads cases from stdin: "<state>\n<last start tag>\n<byte count>\n<bytes>\n", prints one JSON array of tokens per case
#include "../src/html_tokenizer.hpp"
#include <cstdio>
#include <iostream>
#include <string>
using namespace ppe;
static void js(std::string &o, const std::string &s) {
    o += '"';
    for (unsigned char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += (char)c; } else if (c < 0x20) { char b[8]; snprintf(b, 8, "\\u%04x", c); o += b; } else o += (char)c; }
    o += '"';
}
int main() {
    std::string state, last, nstr;
    while (std::getline(std::cin, state) && std::getline(std::cin, last) && std::getline(std::cin, nstr)) {
        const size_t n = std::stoul(nstr);
        std::string in(n, '\0'); std::cin.read(&in[0], (std::streamsize)n); std::cin.get();
        Tokenizer t(in);
        if (state == "PLAINTEXT state") t.set_state(Tokenizer::PLAINTEXT);
        else if (state == "RCDATA state") t.set_state(Tokenizer::RCDATA);
        else if (state == "RAWTEXT state") t.set_state(Tokenizer::RAWTEXT);
        else if (state == "Script data state") t.set_state(Tokenizer::ScriptData);
        else if (state == "CDATA section state") { t.set_state(Tokenizer::CDATASection); t.set_allow_cdata(true); }
        if (!last.empty()) t.set_last_start_tag(last);
        std::string o = "["; bool first = true; std::string chars; bool havechars = false;
        auto flush = [&]() { if (!havechars) return; if (!first) o += ','; first = false; o += "[\"Character\","; js(o, chars); o += ']'; chars.clear(); havechars = false; };
        Token k;
        while (t.next(k)) {
            if (k.type == Token::EndOfFile) break;
            if (k.type == Token::Character) { chars += k.data; havechars = true; continue; }
            flush();
            if (!first) o += ','; first = false;
            if (k.type == Token::StartTag) { o += "[\"StartTag\","; js(o, k.name); o += ",{"; for (size_t i = 0; i < k.attrs.size(); ++i) { if (i) o += ','; js(o, k.attrs[i].name); o += ':'; js(o, k.attrs[i].value); } o += '}'; if (k.self_closing) o += ",true"; o += ']'; }
            else if (k.type == Token::EndTag) { o += "[\"EndTag\","; js(o, k.name); o += ']'; }
            else if (k.type == Token::Comment) { o += "[\"Comment\","; js(o, k.data); o += ']'; }
            else if (k.type == Token::ProcessingInstruction) { o += "[\"ProcessingInstruction\","; js(o, k.name); o += ','; js(o, k.data); o += ']'; }
            else if (k.type == Token::Doctype) { o += "[\"DOCTYPE\","; if (k.name_missing) o += "null"; else js(o, k.name); o += ','; if (k.public_missing) o += "null"; else js(o, k.public_id); o += ','; if (k.system_missing) o += "null"; else js(o, k.system_id); o += k.force_quirks ? ",false]" : ",true]"; }
        }
        flush();
        o += "]";
        std::cout << o << "\n";
    }
}
