// Riptide - RBF0 documents (see rbf.h for the format): our own implementation of mod-sdk's interface.
#include "rbf.h"

#include <cstring>
#include <map>

namespace modsdk::rbf {
namespace {
bool fail(std::string* e, const char* why) {
    if (e) *e = why;
    return false;
}
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool wide = false;
    std::vector<std::string> names;
    bool take(void* out, size_t n) {
        if (size_t(end - p) < n) return false;
        memcpy(out, p, n);
        p += n;
        return true;
    }
    bool bytes(std::vector<uint8_t>& out, size_t n) {
        if (size_t(end - p) < n) return false;
        out.assign(p, p + n);
        p += n;
        return true;
    }
    // After the index and the type byte: the name, when this is its first use.
    bool name(uint8_t index, std::string& out) {
        if (index > names.size()) return false;
        if (index == names.size()) {
            int16_t n = 0;
            if (!take(&n, 2) || n < 0 || size_t(end - p) < size_t(n)) return false;
            names.emplace_back(reinterpret_cast<const char*>(p), size_t(n));
            p += n;
        }
        out = names[index];
        return true;
    }
};

bool readToken(Reader& r, Node& out, uint8_t index, int depth, std::string* e) {
    if (depth > 200) return fail(e, "it nests too deep");
    uint8_t type = 0;
    if (!r.take(&type, 1)) return fail(e, "it ends inside a token");
    if (index == 0xFD) {
        int32_t n = 0;
        out.kind = Node::Kind::Payload;
        if (type != 0xFF || !r.take(&n, 4) || n < 0 || !r.bytes(out.data, size_t(n))) return fail(e, "a bad payload");
        return true;
    }
    if (index > 0xFD) return fail(e, "an unknown marker");
    if (!r.name(index, out.name)) return fail(e, "a bad name");
    if (type == 0) {
        out.kind = Node::Kind::Struct;
        if (!r.take(out.shape, 6)) return fail(e, "it ends inside an element's head");
        for (;;) {
            uint8_t next = 0;
            if (!r.take(&next, 1)) return fail(e, "it ends inside an element");
            if (next == 0xFF) {
                uint8_t ff = 0;
                return (r.take(&ff, 1) && ff == 0xFF) || fail(e, "a bad close");
            }
            Node child;
            if (!readToken(r, child, next, depth + 1, e)) return false;
            out.children.push_back(std::move(child));
        }
    }
    out.kind = Node::Kind::Value;
    out.type = type;
    size_t n = 0;
    switch (type) {
    case 0x10: case 0x40: n = r.wide ? 8 : 4; break;
    case 0x20: case 0x30: break;
    case 0x50: n = 12; break;
    case 0x60: {
        int16_t len = 0;
        if (!r.take(&len, 2) || len < 0) return fail(e, "a bad string");
        n = size_t(len);
        break;
    }
    default: return fail(e, "an unknown value type");
    }
    return r.bytes(out.data, n) || fail(e, "it ends inside a value");
}

struct Writer {
    std::vector<uint8_t>& out;
    std::map<std::string, size_t> names;
    void put(const void* d, size_t n) {
        const auto* b = static_cast<const uint8_t*>(d);
        if (n) out.insert(out.end(), b, b + n);
    }
    bool head(const Node& n, uint8_t type) {
        const auto it = names.find(n.name);
        const bool fresh = it == names.end();
        const size_t index = fresh ? names.size() : it->second;
        if (index >= 0xFD || n.name.size() > 0x7FFF) return false;
        const uint8_t h[2] = {uint8_t(index), type};
        put(h, 2);
        if (fresh) {
            names.emplace(n.name, index);
            const auto len = int16_t(n.name.size());
            put(&len, 2);
            put(n.name.data(), n.name.size());
        }
        return true;
    }
    bool node(const Node& n) {
        if (n.kind == Node::Kind::Payload) {
            const uint8_t m[2] = {0xFD, 0xFF};
            const auto len = int32_t(n.data.size());
            put(m, 2);
            put(&len, 4);
            put(n.data.data(), n.data.size());
            return true;
        }
        if (n.kind == Node::Kind::Value) {
            if (!head(n, n.type)) return false;
            if (n.type == 0x60) {
                if (n.data.size() > 0x7FFF) return false;
                const auto len = int16_t(n.data.size());
                put(&len, 2);
            }
            put(n.data.data(), n.data.size());
            return true;
        }
        if (!head(n, 0)) return false;
        put(n.shape, 6);
        for (const Node& c : n.children)
            if (!node(c)) return false;
        const uint8_t close[2] = {0xFF, 0xFF};
        put(close, 2);
        return true;
    }
};
Node value(std::string_view name, uint8_t type, const void* d, size_t n) {
    Node v;
    v.kind = Node::Kind::Value;
    v.name = std::string(name);
    v.type = type;
    const auto* b = static_cast<const uint8_t*>(d);
    if (n) v.data.assign(b, b + n);
    return v;
}
}  // namespace

const Node* Node::child(std::string_view n) const {
    for (const Node& c : children)
        if (c.kind == Kind::Struct && c.name == n) return &c;
    return nullptr;
}
Node* Node::child(std::string_view n) { return const_cast<Node*>(static_cast<const Node*>(this)->child(n)); }
std::string Node::text() const {
    for (const Node& c : children)
        if (c.kind == Kind::Payload) {
            size_t n = 0;
            while (n < c.data.size() && c.data[n]) ++n;
            return std::string(reinterpret_cast<const char*>(c.data.data()), n);
        }
    return {};
}
void Node::set_text(std::string_view t) {
    std::vector<uint8_t> d(t.begin(), t.end());
    d.push_back(0);
    for (Node& c : children)
        if (c.kind == Kind::Payload) {
            c.data = std::move(d);
            return;
        }
    Node p;
    p.kind = Kind::Payload;
    p.data = std::move(d);
    children.push_back(std::move(p));
}
std::string Node::string() const {
    return kind == Kind::Value && type == 0x60 ? std::string(data.begin(), data.end()) : std::string();
}

bool parse(const uint8_t* bytes, size_t size, Document& out, std::string* error) {
    if (!bytes || size < 8 || memcmp(bytes, "RBF0", 4) != 0) return fail(error, "not an RBF0 document");
    Reader r{bytes + 4, bytes + size};
    const uint8_t mark[4] = {0xFB, 0xFF, 0x01, 0x00};
    out = {};
    if (memcmp(r.p, mark, 4) == 0) {
        out.wide = r.wide = true;
        r.p += 4;
    }
    uint8_t index = 0;
    if (!r.take(&index, 1)) return fail(error, "no root");
    if (!readToken(r, out.root, index, 0, error)) return false;
    return r.p == r.end || fail(error, "there is more after the root");
}
bool write(const Document& doc, std::vector<uint8_t>& out, std::string* error) {
    out.assign({'R', 'B', 'F', '0'});
    if (doc.wide) out.insert(out.end(), {0xFB, 0xFF, 0x01, 0x00});
    Writer w{out};
    return w.node(doc.root) || fail(error, "too many names, or one too long");
}
void compute_shape(Node& n) {
    int16_t count = 0;
    for (const Node& c : n.children)
        if (c.kind == Node::Kind::Value && (c.type == 0x60 || c.name == "key")) ++count;
    n.shape[0] = n.shape[1] = 0;
    n.shape[2] = count;
}
Node make(std::string_view name, std::vector<Node> children) {
    Node n;
    n.name = std::string(name);
    n.children = std::move(children);
    compute_shape(n);
    return n;
}
Node make_typed(std::string_view name, std::string_view type, std::vector<Node> children) {
    children.insert(children.begin(), value_string("type", type));
    return make(name, std::move(children));
}
Node element(std::string_view name, std::string_view text) {
    Node n = make(name, {});
    n.set_text(text);
    return n;
}
Node value_int(std::string_view name, int64_t v) { return value(name, 0x10, &v, 8); }
Node value_double(std::string_view name, double v) { return value(name, 0x40, &v, 8); }
Node value_bool(std::string_view name, bool v) { return value(name, v ? 0x20 : 0x30, nullptr, 0); }
Node value_string(std::string_view name, std::string_view v) { return value(name, 0x60, v.data(), v.size()); }
Node* find_named(Node& root, std::string_view name) {
    if (root.kind != Node::Kind::Struct) return nullptr;
    const Node* n = root.child("Name");
    if (n && n->text() == name) return &root;
    for (Node& c : root.children)
        if (Node* f = find_named(c, name)) return f;
    return nullptr;
}
Node* parent_of(Node& root, const Node* child) {
    if (root.kind != Node::Kind::Struct) return nullptr;
    for (Node& c : root.children) {
        if (&c == child) return &root;
        if (Node* f = parent_of(c, child)) return f;
    }
    return nullptr;
}
}  // namespace modsdk::rbf
