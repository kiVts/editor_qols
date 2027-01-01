#include "mc_editor.h"
#include "native_patterns.h"

#include "game.h"
#include "log.h"
#include "resolve.h"

#include <windows.h>
#include <algorithm>
#include <cstring>

namespace logic_search::mc {
namespace {
using qol_edit::rd_or;

// ---- offsets inside blocks, ports and nodes: spelled out in the patterns named in native_patterns.h --------------------
constexpr size_t kId = 0x08, kX = 0x0c, kY = 0x10, kOutputs = 0x20, kInputs = 0x38; // block (rings: data, cap, head, count)
constexpr size_t kHidden = 0x20;                                                    // input
constexpr size_t kOwner = 0x08, kIndex = 0x10;                                      // output
constexpr size_t kNodeLabel = 0x00, kNodeText = 0x10, kNodeMode = 0x30, kNodeType = 0x34, kNodeBlock = 0x48;
constexpr size_t kPlateSize = 0x48, kPlates = 63;
constexpr uint32_t kMost = 65536; // more blocks than this: not a block list

struct Ring {
    Ptr data;
    uint32_t capacity, head, count;
};
struct Fields {
    size_t state = 0, selected = 0, blocks = 0, nodes = 0, bridges = 0, plates = 0, renderer = 0, iface = 0;
    size_t properties = 0, properties_shown = 0;
    size_t inventory = 0, inventory_open = 0; // in the interface, in the inventory
};
Fields at;
Functions fn;

// The game's XML writer and document, as Link Tracer uses them; the document is a rapidxml one.
struct Writer {
    Ptr buffer = 0;
    uint32_t capacity = 0, padding = 0;
    Ptr stream = 0, document = 0;
    uint32_t mode = 0;
    bool writing = true;
};
struct Options {
    Ptr definitions = 0, context = 0;
    uint32_t flags = 1; // the definition, without the values of the moment
};
static_assert(sizeof(Writer) == 40 && sizeof(Options) == 24);
constexpr size_t kDocumentSize = 0x4a0;
constexpr size_t kXmlName = 0x00, kXmlValue = 0x08, kXmlNameSize = 0x10, kXmlValueSize = 0x18, kXmlFirstChild = 0x30,
                 kXmlLastChild = 0x38, kXmlFirstAttribute = 0x40, kXmlNext = 0x58, kXmlNextAttribute = 0x30;
using Document = Ptr (*)(Ptr memory, bool writing);
using Reference = void (*)(Ptr* slot, Ptr document);
using Visit = void (*)(Writer*, Options*, Ptr parent, const char* name, Ptr block);
using Catalogue = Ptr (*)();
using BoxSelected = bool (*)(Ptr editor, Ptr block);
Document make_document = nullptr;
Reference refer = nullptr;
Visit visit = nullptr;
Catalogue catalogue = nullptr;
BoxSelected box_selected = nullptr;

template <class T> T& field(Ptr p, size_t offset) { return *reinterpret_cast<T*>(p + offset); }
Ptr entry(const Ring& r, uint32_t i) { return field<Ptr>(r.data, size_t((r.head + i) % r.capacity) * 8); }
bool sane(const Ring& r) { return !r.count || (r.data && r.capacity && r.count <= r.capacity && r.count <= kMost); }
template <class R, class... A> R call(Ptr object, size_t slot, A... a) {
    return reinterpret_cast<R (*)(Ptr, A...)>(field<Ptr>(field<Ptr>(object, 0), slot * 8))(object, a...);
}
int port_type(Ptr port) { return call<int>(port, 2); }
bool hidden(Ptr port) {
    const Ptr input = call<Ptr>(port, 0);
    return input && field<uint8_t>(input, kHidden);
}
int block_type(Ptr block) { return call<int>(block, 0); }

// ---- raw work, each run inside guarded() (no objects that need unwinding) -----------------------------------------------
template <class F> bool guarded(F&& f) {
    __try {
        return f();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int visible_inputs(const Ring& inputs, uint32_t before) {
    int n = 0;
    for (uint32_t i = 0; i < inputs.count && i < before; ++i) n += field<uint8_t>(entry(inputs, i), kHidden) == 0;
    return n;
}
int rows(Ptr block) {
    const Ring& in = field<Ring>(block, kInputs);
    return block_rows(int(field<Ring>(block, kOutputs).count), visible_inputs(in, in.count));
}
Point place(Ptr block) { return {field<float>(block, kX), field<float>(block, kY)}; }

struct Collect {
    Piece* out = nullptr;
    size_t capacity = 0, count = 0;
};
bool collect(Ptr editor, Collect& c) {
    const Ring& blocks = field<Ring>(editor, at.blocks);
    const Ring& nodes = field<Ring>(editor, at.nodes);
    if (!sane(blocks) || !sane(nodes)) return false;
    for (uint32_t i = 0; i < blocks.count && c.count < c.capacity; ++i) {
        const Ptr b = entry(blocks, i);
        c.out[c.count++] = {b, 0, field<int>(b, kId), block_type(b)};
    }
    for (uint32_t i = 0; i < nodes.count && c.count < c.capacity; ++i) {
        const Ptr n = entry(nodes, i), b = field<Ptr>(n, kNodeBlock);
        if (b) c.out[c.count++] = {b, n, field<int>(b, kId), field<int>(n, kNodeType) << 1 | (field<int>(n, kNodeMode) == 1)};
    }
    return true;
}
size_t pieces(Ptr editor) {
    size_t n = 0;
    return guarded([&] {
        const Ring& blocks = field<Ring>(editor, at.blocks);
        const Ring& nodes = field<Ring>(editor, at.nodes);
        n = size_t(blocks.count) + nodes.count;
        return sane(blocks) && sane(nodes);
    }) ? n : 0;
}

uint8_t port_bits(Ptr block) {
    uint8_t bits = 0;
    for (const size_t list : {kInputs, kOutputs}) {
        const Ring& ports = field<Ring>(block, list);
        if (!sane(ports)) continue;
        for (uint32_t i = 0; i < ports.count; ++i)
            if (const Ptr p = entry(ports, i); p && !hidden(p)) bits |= type_bit(port_type(p));
    }
    return bits;
}

// A block's element, flattened: element name, attribute name, value and element number, each text ending in 0.
struct Flat {
    char* data = nullptr;
    size_t capacity = 0, used = 0;
    bool put(const char* text, size_t size) {
        if (used + size + 1 > capacity) return false;
        if (size) std::memcpy(data + used, text, size);
        used += size;
        data[used++] = 0;
        return true;
    }
    bool xml(Ptr base, size_t text, size_t size) {
        const char* t = field<const char*>(base, text);
        const size_t n = t ? field<size_t>(base, size) : 0;
        return n <= capacity && put(t, n);
    }
};
bool flatten(Ptr element, int depth, int& path, Flat& out) {
    const int mine = path++;
    char number[12];
    _itoa_s(mine, number, 10);
    for (Ptr a = field<Ptr>(element, kXmlFirstAttribute); a; a = field<Ptr>(a, kXmlNextAttribute))
        if (!(depth ? out.xml(element, kXmlName, kXmlNameSize) : out.put("", 0)) || !out.xml(a, kXmlName, kXmlNameSize) ||
            !out.xml(a, kXmlValue, kXmlValueSize) || !out.put(number, std::strlen(number)))
            return false;
    if (depth < 4)
        for (Ptr c = field<Ptr>(element, kXmlFirstChild); c; c = field<Ptr>(c, kXmlNext))
            if (!flatten(c, depth + 1, path, out)) return false;
    return true;
}
bool write_block(Ptr block, Flat& out) {
    const Ptr memory = qol_edit::allocate(kDocumentSize);
    if (!memory) return false;
    Writer writer;
    Options options;
    refer(&writer.document, make_document(memory, true));
    visit(&writer, &options, writer.document, "c", block);
    const Ptr element = field<Ptr>(writer.document, kXmlLastChild);
    int path = 0;
    // An element without anything in it isn't kept by the writer: the block has only defaults.
    const bool ok = !field<Ptr>(writer.document, kXmlFirstChild) || flatten(element, 0, path, out);
    refer(&writer.document, 0);
    return ok;
}

bool game_text(Ptr where, std::string& out) {
    qol_edit::GameString t{};
    if (!qol_edit::rd(where, t)) return false;
    if (!t.len) { out.clear(); return true; }
    if (!t.data || t.len > 65536) return false;
    out.resize(t.len);
    return qol_edit::read_raw(out.data(), reinterpret_cast<Ptr>(t.data), t.len);
}
std::string type_name(int type) {
    static std::vector<std::string> names; // the game's list never changes
    if (type < 0 || type > 255) return {};
    if (names.size() <= size_t(type)) names.resize(size_t(type) + 1);
    std::string& name = names[size_t(type)];
    if (name.empty()) {
        Ptr list = 0;
        guarded([&] { list = field<Ptr>(catalogue(), 0); return true; });
        if (!list || !game_text(list + size_t(type) * 0x80 + 0x20, name)) name.clear();
    }
    return name;
}
} // namespace

const Functions& functions() { return fn; }
uint32_t state(Ptr editor) { return rd_or<uint32_t>(editor + at.state); }
Ptr selected(Ptr editor) { return rd_or<Ptr>(editor + at.selected); }
Ptr renderer(Ptr editor) { return editor + at.renderer; }
bool plate_mesh(Ptr editor, Ptr mesh) {
    return mesh >= editor + at.plates && mesh < editor + at.plates + kPlates * kPlateSize;
}
Ptr interface_of(Ptr editor) { return editor ? rd_or<Ptr>(editor + at.iface) : 0; }
float properties_width(Ptr editor) {
    const Ptr panel = rd_or<Ptr>(editor + at.properties);
    const float width = panel && rd_or<uint8_t>(panel + at.properties_shown) ? rd_or<float>(panel + 0x10) : 0;
    return width > 0 && width < 3 ? width : 0;
}
bool inventory_open(Ptr editor) {
    const Ptr inventory = rd_or<Ptr>(interface_of(editor) + at.inventory);
    return inventory && rd_or<uint8_t>(inventory + at.inventory_open);
}

bool list(Ptr editor, std::vector<Piece>& out) {
    const size_t n = pieces(editor);
    out.resize(n);
    Collect c{out.data(), n, 0};
    const bool ok = guarded([&] { return collect(editor, c); });
    out.resize(ok ? c.count : 0);
    return ok;
}

bool read(const Piece& piece, std::vector<std::string>& texts, uint8_t& ports) {
    texts.clear();
    ports = 0;
    if (!guarded([&] { ports = port_bits(piece.block); return true; })) return false;
    if (piece.node) {
        std::string text;
        add_text(texts, node_kind(piece.type >> 1, piece.type & 1));
        if (!game_text(piece.node + kNodeLabel, text)) return false;
        add_text(texts, text);
        if (game_text(piece.node + kNodeText, text)) add_text(texts, text);
        return true;
    }
    static std::vector<char> memory(512 * 1024); // a script is at most a few thousand letters
    Flat flat{memory.data(), memory.size(), 0};
    if (!guarded([&] { return write_block(piece.block, flat); })) return false;
    std::vector<Attribute> attributes;
    for (size_t i = 0; i < flat.used;) {
        const char* part[4]{};
        for (const char*& p : part) {
            p = flat.data + i;
            i += std::strlen(p) + 1;
            if (i > flat.used) return false;
        }
        attributes.push_back({part[0], part[1], part[2], std::atoi(part[3])});
    }
    texts = block_texts(piece.type, type_name(piece.type), attributes);
    return true;
}

namespace {
struct Planner {
    Plan* plan;
    AlphaOf alpha_of;
    WireAlpha wire_alpha;
};
// Room for everything is made before: nothing here allocates.
bool plan_wire(Ptr block, uint32_t input, Planner& p) {
    const Ring& inputs = field<Ring>(block, kInputs);
    const Ptr port = entry(inputs, input);
    if (!port || hidden(port)) return true;
    const Ptr source = call<Ptr>(port, 9);
    const Ptr from = source ? field<Ptr>(source, kOwner) : 0;
    if (!from || p.plan->wires.size() == p.plan->wires.capacity()) return true;
    const Point start = pin_at(place(from), rows(from), visible_inputs(field<Ring>(from, kInputs), field<uint32_t>(source, kIndex)), true);
    const Point end = pin_at(place(block), rows(block), visible_inputs(inputs, input), false);
    p.plan->wires.push_back({start, end, p.wire_alpha(from, block, port_type(port))});
    return true;
}
bool plan_all(Ptr editor, const Piece* pieces, size_t count, Planner& p) {
    // What is selected is drawn as it is: its properties are being looked at, or it is about to be moved, copied or deleted.
    const Ptr chosen = field<Ptr>(editor, at.selected);
    for (size_t i = 0; i < count; ++i) {
        const Ptr b = pieces[i].block;
        p.plan->blocks.push_back({place(b), b == chosen || box_selected(editor, b) ? 1.f : p.alpha_of(b)});
    }
    const Ring& blocks = field<Ring>(editor, at.blocks);
    for (uint32_t b = 0; b < blocks.count; ++b) {
        const Ptr block = entry(blocks, b);
        for (uint32_t i = 0; i < field<Ring>(block, kInputs).count; ++i) plan_wire(block, i, p);
    }
    const Ring& bridges = field<Ring>(editor, at.bridges); // the canvas function looks at a node's first input only
    if (!sane(bridges)) return false;
    for (uint32_t b = 0; b < bridges.count; ++b)
        if (const Ptr block = entry(bridges, b); field<Ring>(block, kInputs).count) plan_wire(block, 0, p);
    return true;
}
size_t input_count(Ptr editor) {
    size_t n = 0;
    guarded([&] {
        const Ring& blocks = field<Ring>(editor, at.blocks);
        for (uint32_t b = 0; b < blocks.count; ++b) n += field<Ring>(entry(blocks, b), kInputs).count;
        n += field<Ring>(editor, at.bridges).count;
        return true;
    });
    return std::min<size_t>(n, 1u << 20);
}
} // namespace

bool plan(Ptr editor, Plan& out, AlphaOf alpha_of, WireAlpha wire_alpha) {
    static std::vector<Piece> all;
    out.clear();
    if (!list(editor, all)) return false;
    out.blocks.reserve(all.size());
    out.wires.reserve(input_count(editor));
    Planner p{&out, alpha_of, wire_alpha};
    if (guarded([&] { return plan_all(editor, all.data(), all.size(), p); })) return true;
    out.clear();
    return false;
}

// ---- binding ---------------------------------------------------------------------------------------------------------------
namespace {
Ptr call_target(Ptr where) {
    int32_t rel = 0;
    return rd_or<uint8_t>(where) == 0xE8 && qol_edit::rd(where + 1, rel) ? where + 5 + Ptr(intptr_t(rel)) : 0;
}
// The ring whose data, capacity and head fields a loop reads: their offsets must fit together.
size_t ring_at(Ptr window, int data, int capacity, int head) {
    const size_t d = rd_or<uint32_t>(window + data);
    return d >= 0x40 && d < 0x10000 && rd_or<uint32_t>(window + capacity) == d + 8 && rd_or<uint32_t>(window + head) == d + 12 ? d : 0;
}
} // namespace

bool bind(std::string& why) {
    namespace pt = patterns;
    why = "the game's microcontroller editor differs from the supported version";
    auto find = [](const char* pattern) { return native_find_pattern(pattern); };
    fn.canvas = qol_edit::find_quiet(pt::canvas_entry);
    const Ptr chosen = find(pt::canvas_state), blocks = find(pt::block_loop), plate = find(pt::plate), text = find(pt::block_text),
              nodes = find(pt::node_loop), bridges = find(pt::bridge_loop), wire = find(pt::wire_draw), names = find(pt::catalogue), ui = find(pt::mouse_over_ui);
    if (!fn.canvas || !chosen || !blocks || !plate || !text || !nodes || !bridges || !wire || !names || !ui || !find(pt::wire_input) ||
        !find(pt::wire_source) || !find(pt::wire_type) || !find(pt::wire_index))
        return false;
    at.state = rd_or<uint32_t>(fn.canvas + pt::canvas_state_mode);
    at.selected = rd_or<uint32_t>(chosen + pt::canvas_selected);
    at.blocks = ring_at(blocks, pt::blocks_data, pt::blocks_capacity, pt::blocks_head);
    at.nodes = ring_at(nodes, pt::nodes_data, pt::nodes_capacity, pt::nodes_head);
    at.bridges = ring_at(bridges, pt::bridges_data, pt::bridges_capacity, pt::bridges_head);
    at.plates = rd_or<uint32_t>(plate + pt::plate_meshes);
    at.renderer = rd_or<uint32_t>(plate + pt::plate_renderer);
    fn.over_ui = ui;
    at.iface = rd_or<uint32_t>(ui + pt::ui_interface);
    at.inventory = rd_or<uint32_t>(ui + pt::ui_inventory);
    at.inventory_open = rd_or<uint32_t>(ui + pt::ui_inventory_open);
    at.properties = rd_or<uint32_t>(ui + pt::ui_properties);
    at.properties_shown = rd_or<uint8_t>(ui + pt::ui_properties_shown);
    if (at.state != rd_or<uint32_t>(ui + pt::ui_state) || !at.iface || !at.inventory || !at.inventory_open) return false;
    fn.draw_mesh = call_target(plate + pt::plate_call);
    fn.draw_text = call_target(text + pt::block_text_call);
    fn.draw_wire = call_target(wire + pt::wire_draw_call);
    if (!at.state || !at.selected || !at.blocks || !at.nodes || !at.bridges || !at.plates || !at.renderer || !fn.draw_wire) return false;
    // The two draw functions start alike; each call must lead to one of the matches, or to one with another mod's jump on it.
    for (const Ptr draw : {fn.draw_mesh, fn.draw_text}) {
        uint8_t code[0x4c]{};
        if (!draw || !qol_edit::read_raw(code, draw, sizeof code)) return false;
        const char* c = pt::prim_mesh;
        for (size_t i = 0; i < sizeof code && *c; ++i) {
            const bool any = *c == '?';
            const auto want = any ? 0 : uint8_t(std::strtoul(std::string(c, 2).c_str(), nullptr, 16));
            if (!any && code[i] != want && !(code[0] == 0xE9 && i < 5)) return false;
            c += c[2] ? 3 : 2;
        }
    }
    box_selected = reinterpret_cast<BoxSelected>(call_target(blocks + pt::box_selected_call));
    if (!box_selected) return false;
    why = "the game's microcontroller writer differs from the supported version";
    make_document = reinterpret_cast<Document>(game_live_if_mapped(0x140190720));
    refer = reinterpret_cast<Reference>(game_live_if_mapped(0x1408d03d0));
    visit = reinterpret_cast<Visit>(find(pt::visitor));
    catalogue = reinterpret_cast<Catalogue>(call_target(names + pt::catalogue_call));
    if (!make_document || !refer || !visit || !catalogue) return false;
    why.clear();
    return true;
}

} // namespace logic_search::mc
