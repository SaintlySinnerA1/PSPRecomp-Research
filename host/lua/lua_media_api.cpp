// The media half of the Lua API: models (load, animate, draw), world drawing
// (lines, boxes), the HUD, sound and music. See MODDING.md for the API.

#include "console.hpp"
#include "game_adapter.hpp"
#include "console_lua.hpp"
#include "console_lua_internal.hpp"
#include "mod_anim.hpp"
#include "mod_assets.hpp"
#include "mod_audio.hpp"
#include "mod_collision.hpp"
#include "mod_dao.hpp"
#include "mod_render.hpp"
#include "mod_retarget.hpp"
#include "mod_sky.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace vcs::lua_detail {
namespace {

constexpr const char *kModelType = "mod.model";
constexpr const char *kInstanceType = "mod.instance";
constexpr const char *kSoundType = "mod.sound";

float g_dt = 1.0f / 30.0f;
std::chrono::steady_clock::time_point g_last_frame{};
std::map<std::string, std::weak_ptr<mod::ModelAsset>> g_model_cache;
std::map<std::string, std::weak_ptr<const mod::Sound>> g_sound_cache;
std::map<std::string, std::uint32_t> g_texture_cache;

// A path from a script: absolute, or relative to the mods folder.
std::filesystem::path resolve_path(lua_State *L, int index) {
    std::filesystem::path path(luaL_checkstring(L, index));
    if (path.is_relative()) path = lua_mods_directory() / path;
    return path.lexically_normal();
}

float opt_float(lua_State *L, int index, float fallback) {
    return lua_isnoneornil(L, index) ? fallback : static_cast<float>(luaL_checknumber(L, index));
}

float field_float(lua_State *L, int table, const char *name, float fallback) {
    if (!lua_istable(L, table)) return fallback;
    lua_getfield(L, table, name);
    const float value = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : fallback;
    lua_pop(L, 1);
    return value;
}

bool field_bool(lua_State *L, int table, const char *name, bool fallback) {
    if (!lua_istable(L, table)) return fallback;
    lua_getfield(L, table, name);
    const bool value = lua_isnil(L, -1) ? fallback : lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return value;
}

// A colour: {r, g, b[, a]} in 0..1, "#rrggbb[aa]", or 0xRRGGBB.
void read_color(lua_State *L, int index, float out[4]) {
    out[0] = out[1] = out[2] = out[3] = 1.0f;
    if (lua_isnoneornil(L, index)) return;
    if (lua_istable(L, index)) {
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, index, i + 1);
            if (lua_isnumber(L, -1)) out[i] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        return;
    }
    if (lua_type(L, index) == LUA_TSTRING) {
        std::string text = lua_tostring(L, index);
        if (!text.empty() && text[0] == '#') text.erase(0, 1);
        if (text.size() != 6u && text.size() != 8u) luaL_error(L, "colour must be #rrggbb or #rrggbbaa");
        const unsigned long value = std::strtoul(text.c_str(), nullptr, 16);
        if (text.size() == 6u) {
            out[0] = ((value >> 16u) & 0xFFu) / 255.0f;
            out[1] = ((value >> 8u) & 0xFFu) / 255.0f;
            out[2] = (value & 0xFFu) / 255.0f;
        } else {
            out[0] = ((value >> 24u) & 0xFFu) / 255.0f;
            out[1] = ((value >> 16u) & 0xFFu) / 255.0f;
            out[2] = ((value >> 8u) & 0xFFu) / 255.0f;
            out[3] = (value & 0xFFu) / 255.0f;
        }
        return;
    }
    const auto value = static_cast<std::uint32_t>(luaL_checkinteger(L, index));
    out[0] = ((value >> 16u) & 0xFFu) / 255.0f;
    out[1] = ((value >> 8u) & 0xFFu) / 255.0f;
    out[2] = (value & 0xFFu) / 255.0f;
}

std::uint32_t arg_color(lua_State *L, int index) {
    float c[4];
    read_color(L, index, c);
    return mod::pack_rgba(c[0], c[1], c[2], c[3]);
}

mod::Vec3 arg_vec3(lua_State *L, int index) {
    return {static_cast<float>(luaL_checknumber(L, index)), static_cast<float>(luaL_checknumber(L, index + 1)),
            static_cast<float>(luaL_checknumber(L, index + 2))};
}

// --- models ----------------------------------------------------------------

struct ModelBox {
    std::shared_ptr<mod::ModelAsset> asset;
};

struct InstanceBox {
    std::unique_ptr<mod::ModelInstance> instance;
};

struct SoundBox {
    std::shared_ptr<const mod::Sound> sound;
};

template <typename T>
T *new_box(lua_State *L, const char *type) {
    void *memory = lua_newuserdatauv(L, sizeof(T), 0);
    T *box = new (memory) T();
    luaL_setmetatable(L, type);
    return box;
}

template <typename T>
int gc_box(lua_State *L) {
    static_cast<T *>(lua_touserdata(L, 1))->~T();
    return 0;
}

ModelBox &check_model(lua_State *L, int index) { return *static_cast<ModelBox *>(luaL_checkudata(L, index, kModelType)); }

mod::ModelInstance &check_instance(lua_State *L, int index) {
    InstanceBox &box = *static_cast<InstanceBox *>(luaL_checkudata(L, index, kInstanceType));
    if (!box.instance) luaL_error(L, "model instance already freed");
    return *box.instance;
}

// "dao:name" or a .mmh path: a Dragon Age: Origins model (see mod_dao.hpp).
bool is_dao_name(const std::string &text) {
    if (text.rfind("dao:", 0) == 0) return true;
    if (text.size() < 4u) return false;
    std::string extension = text.substr(text.size() - 4u);
    for (char &c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return extension == ".mmh";
}

// A string or a list of strings from opts[name].
std::vector<std::string> field_strings(lua_State *L, int table, const char *name) {
    std::vector<std::string> out;
    if (!lua_istable(L, table)) return out;
    lua_getfield(L, table, name);
    if (lua_type(L, -1) == LUA_TSTRING) {
        out.emplace_back(lua_tostring(L, -1));
    } else if (lua_istable(L, -1)) {
        const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, -1));
        for (lua_Integer i = 1; i <= count; ++i) {
            lua_rawgeti(L, -1, i);
            if (lua_type(L, -1) == LUA_TSTRING) out.emplace_back(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return out;
}

std::shared_ptr<mod::ModelAsset> load_dao_asset(lua_State *L, std::string &key) {
    std::string name = luaL_checkstring(L, 1);
    if (name.rfind("dao:", 0) == 0) name = name.substr(4);
    mod::dao::LoadOptions options;
    options.parts = field_strings(L, 2, "parts");
    options.animations = field_strings(L, 2, "animations");
    options.folders.push_back(lua_mods_directory());
    if (lua_istable(L, 2)) {  // hair = {r, g, b}
        lua_getfield(L, 2, "hair");
        if (lua_istable(L, -1))
            for (int i = 0; i < 3; ++i) {
                lua_rawgeti(L, -1, i + 1);
                options.hair_color[i] = static_cast<float>(luaL_optnumber(L, -1, options.hair_color[i]));
                lua_pop(L, 1);
            }
        lua_pop(L, 1);
    }
    const std::filesystem::path as_path = lua_mods_directory() / name;
    std::error_code ec;
    if (std::filesystem::is_regular_file(as_path, ec)) {
        options.folders.insert(options.folders.begin(), as_path.parent_path());
        name = as_path.string();
    }
    key = "dao:" + name;
    for (const std::string &part : options.parts) key += "|p:" + part;
    for (const std::string &animation : options.animations) key += "|a:" + animation;
    for (const float c : options.hair_color) key += "|h:" + std::to_string(c);
    std::shared_ptr<mod::ModelAsset> asset = g_model_cache[key].lock();
    if (!asset) {
        asset = mod::make_model_asset(mod::dao::load_model(name, options), key);
        g_model_cache[key] = asset;
        for (const std::string &warning : asset->model.warnings)
            console_print("model " + std::filesystem::path(name).filename().string() + ": " + warning);
    }
    return asset;
}

// model.load(path[, {parts = {...}, animations = "glob" | {...}}])
int l_model_load(lua_State *L) {
    if (is_dao_name(luaL_checkstring(L, 1))) {
        std::string key;
        new_box<ModelBox>(L, kModelType)->asset = load_dao_asset(L, key);
        return 1;
    }
    const std::filesystem::path path = resolve_path(L, 1);
    const std::string key = path.string();
    std::shared_ptr<mod::ModelAsset> asset = g_model_cache[key].lock();
    if (!asset) {
        asset = mod::load_model_asset(path);
        g_model_cache[key] = asset;
        for (const std::string &warning : asset->model.warnings)
            console_print("model " + path.filename().string() + ": " + warning);
    }
    new_box<ModelBox>(L, kModelType)->asset = asset;
    return 1;
}

// model.retarget(target, source, map [, options]) -> a copy of target with
// the source's animations made for its skeleton. map: {target joint name =
// source joint name, ...}. options: root (target name; default the first
// paired joint in the target), up / left / right (target names of the joints
// that show which way is up and left; default Head, LeftUpLeg, RightUpLeg),
// fps (30), filter (source names containing this), prefix, in_place, props
// ({source node = target joint}: weapon hard points such as Prop01 carried
// over as new nodes hung from that joint, keeping the source's grip).
int l_model_retarget(lua_State *L) {
    const ModelBox &target = check_model(L, 1);
    const ModelBox &source = check_model(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    const mod::Model &t = target.asset->model;
    const mod::Model &s = source.asset->model;
    const auto find = [](const mod::Model &m, const std::string &name) {
        for (std::size_t i = 0; i < m.nodes.size(); ++i)
            if (m.nodes[i].name == name) return static_cast<int>(i);
        return -1;
    };
    mod::RetargetOptions options;
    for (std::size_t i = 0; i < t.nodes.size(); ++i) {
        lua_getfield(L, 3, t.nodes[i].name.c_str());
        if (lua_isstring(L, -1)) {
            const std::string name = lua_tostring(L, -1);
            const int node = find(s, name);
            if (node < 0) luaL_error(L, "retarget: the source has no joint '%s'", name.c_str());
            options.pairs.push_back({static_cast<int>(i), node});
        }
        lua_pop(L, 1);
    }
    const auto pair_named = [&](const std::string &name) {
        const int node = find(t, name);
        for (std::size_t i = 0; i < options.pairs.size(); ++i)
            if (options.pairs[i].target == node) return static_cast<int>(i);
        luaL_error(L, "retarget: '%s' is not a paired joint of the target", name.c_str());
        return -1;
    };
    std::string root, up = "Head", left = "LeftUpLeg", right = "RightUpLeg";
    if (lua_istable(L, 4)) {
        const auto opt_string = [&](const char *key, std::string &out) {
            lua_getfield(L, 4, key);
            if (lua_isstring(L, -1)) out = lua_tostring(L, -1);
            lua_pop(L, 1);
        };
        opt_string("root", root);
        opt_string("up", up);
        opt_string("left", left);
        opt_string("right", right);
        opt_string("filter", options.filter);
        opt_string("prefix", options.prefix);
        lua_getfield(L, 4, "fps");
        if (lua_isnumber(L, -1)) options.fps = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 4, "in_place");
        options.in_place = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, 4, "props");
        if (lua_istable(L, -1)) {
            const int props = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, props) != 0) {
                if (lua_type(L, -2) == LUA_TSTRING && lua_isstring(L, -1)) {
                    const std::string from = lua_tostring(L, -2), onto = lua_tostring(L, -1);
                    const int source_node = find(s, from), parent = find(t, onto);
                    if (source_node < 0) luaL_error(L, "retarget: the source has no node '%s'", from.c_str());
                    if (parent < 0) luaL_error(L, "retarget: the target has no joint '%s'", onto.c_str());
                    if (find(t, from) >= 0) luaL_error(L, "retarget: the target already has a node '%s'", from.c_str());
                    options.props.push_back({source_node, parent});
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    if (options.pairs.empty()) luaL_error(L, "retarget: no joints of the map are in the target");
    options.root = root.empty() ? 0 : pair_named(root);
    options.up = pair_named(up);
    options.left = pair_named(left);
    options.right = pair_named(right);
    mod::Model copy = t;
    const int made = mod::retarget_animations(copy, s, options);
    new_box<ModelBox>(L, kModelType)->asset = mod::share_model_asset(target.asset, std::move(copy), target.asset->path + " (retargeted)");
    lua_pushinteger(L, made);
    return 2;
}

int l_model_instance(lua_State *L) {
    ModelBox &model = check_model(L, 1);
    new_box<InstanceBox>(L, kInstanceType)->instance = std::make_unique<mod::ModelInstance>(model.asset);
    return 1;
}

int l_model_animations(lua_State *L) {
    const mod::Model &model = check_model(L, 1).asset->model;
    lua_createtable(L, static_cast<int>(model.animations.size()), 0);
    for (std::size_t i = 0; i < model.animations.size(); ++i) {
        lua_pushstring(L, model.animations[i].name.c_str());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int l_model_nodes(lua_State *L) {
    const mod::Model &model = check_model(L, 1).asset->model;
    lua_createtable(L, static_cast<int>(model.nodes.size()), 0);
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        lua_pushstring(L, model.nodes[i].name.c_str());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int l_model_info(lua_State *L) {
    const mod::ModelAsset &asset = *check_model(L, 1).asset;
    std::size_t vertices = 0u, triangles = 0u;
    for (const auto &mesh : asset.model.meshes)
        for (const auto &primitive : mesh) {
            vertices += primitive.vertices.size();
            triangles += primitive.indices.size() / 3u;
        }
    lua_createtable(L, 0, 6);
    lua_pushstring(L, asset.path.c_str());
    lua_setfield(L, -2, "path");
    lua_pushinteger(L, static_cast<lua_Integer>(vertices));
    lua_setfield(L, -2, "vertices");
    lua_pushinteger(L, static_cast<lua_Integer>(triangles));
    lua_setfield(L, -2, "triangles");
    lua_pushinteger(L, static_cast<lua_Integer>(asset.model.nodes.size()));
    lua_setfield(L, -2, "nodes");
    lua_pushinteger(L, static_cast<lua_Integer>(asset.model.animations.size()));
    lua_setfield(L, -2, "animations");
    lua_pushinteger(L, static_cast<lua_Integer>(asset.model.images.size()));
    lua_setfield(L, -2, "textures");
    return 1;
}

// Every vertex of the rest pose in model space: skinned ones in bind pose,
// rigid ones placed by their node.
void for_each_rest_vertex(const mod::Model &model, const std::function<void(const mod::Vec3 &)> &grow) {
    for (const auto &mesh : model.meshes)
        for (const auto &primitive : mesh)
            if (primitive.skinned)
                for (const auto &v : primitive.vertices) grow(v.position);
    std::vector<mod::Mat4> global(model.nodes.size());
    std::vector<bool> done(model.nodes.size(), false);
    const std::function<const mod::Mat4 &(int)> world = [&](int n) -> const mod::Mat4 & {
        if (!done[n]) {
            const mod::ModelNode &node = model.nodes[n];
            const mod::Mat4 local = mod::compose(node.translation, node.rotation, node.scale);
            global[n] = node.parent >= 0 ? world(node.parent) * local : local;
            done[n] = true;
        }
        return global[n];
    };
    for (int n = 0; n < static_cast<int>(model.nodes.size()); ++n) {
        const int mesh = model.nodes[n].mesh;
        if (mesh < 0 || mesh >= static_cast<int>(model.meshes.size())) continue;
        const mod::Mat4 &m = world(n);
        for (const auto &primitive : model.meshes[mesh]) {
            if (primitive.skinned) continue;
            for (const auto &v : primitive.vertices) {
                const mod::Vec3 &p = v.position;
                grow({m(0, 0) * p.x + m(0, 1) * p.y + m(0, 2) * p.z + m(0, 3),
                      m(1, 0) * p.x + m(1, 1) * p.y + m(1, 2) * p.z + m(1, 3),
                      m(2, 0) * p.x + m(2, 1) * p.y + m(2, 2) * p.z + m(2, 3)});
            }
        }
    }
}

// model:bounds() -> minx, miny, minz, maxx, maxy, maxz of the vertices in
// the rest pose (model space: Y up, metres for DAO models).
int l_model_bounds(lua_State *L) {
    const mod::Model &model = check_model(L, 1).asset->model;
    mod::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for_each_rest_vertex(model, [&](const mod::Vec3 &p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    });
    if (lo.x > hi.x) return 0;
    for (const float f : {lo.x, lo.y, lo.z, hi.x, hi.y, hi.z}) lua_pushnumber(L, f);
    return 6;
}

// model:support(dx, dy, dz) -> x, y, z: the rest-pose vertex (model space,
// as model:bounds()) farthest along the direction -- a blade's point, a
// bow's tips (with inst:to_world() to follow the drawn model).
int l_model_support(lua_State *L) {
    const mod::Model &model = check_model(L, 1).asset->model;
    const mod::Vec3 d = arg_vec3(L, 2);
    float best = -1e30f;
    mod::Vec3 found{};
    for_each_rest_vertex(model, [&](const mod::Vec3 &p) {
        const float along = p.x * d.x + p.y * d.y + p.z * d.z;
        if (along > best) {
            best = along;
            found = p;
        }
    });
    if (best <= -1e30f) return 0;
    lua_pushnumber(L, found.x);
    lua_pushnumber(L, found.y);
    lua_pushnumber(L, found.z);
    return 3;
}

// inst:play(name | index | nil[, {loop=true, fade=0.2, speed=1}])
int l_inst_play(lua_State *L) {
    mod::ModelInstance &inst = check_instance(L, 1);
    int animation = -1;
    if (lua_type(L, 2) == LUA_TSTRING) {
        animation = inst.find_animation(lua_tostring(L, 2));
        if (animation < 0) return luaL_error(L, "no animation named '%s'", lua_tostring(L, 2));
    } else if (!lua_isnoneornil(L, 2)) {
        animation = static_cast<int>(luaL_checkinteger(L, 2)) - 1;
    }
    inst.play(animation, field_bool(L, 3, "loop", true), field_float(L, 3, "fade", 0.2f),
              field_float(L, 3, "speed", 1.0f));
    return 0;
}

int l_inst_update(lua_State *L) {
    check_instance(L, 1).update(opt_float(L, 2, g_dt));
    return 0;
}

// inst:draw(x, y, z[, yaw[, scale[, {tint=colour, lit=true, pitch=0}]]])
// pitch (radians) tilts the model's +Z end up before the yaw turns it.
int l_inst_draw(lua_State *L) {
    mod::ModelInstance &inst = check_instance(L, 1);
    const mod::Vec3 position = arg_vec3(L, 2);
    const float yaw = opt_float(L, 5, 0.0f);
    const float scale = opt_float(L, 6, 1.0f);
    mod::DrawOptions options;
    float pitch = 0.0f;
    if (lua_istable(L, 7)) {
        lua_getfield(L, 7, "tint");
        if (!lua_isnil(L, -1)) read_color(L, lua_gettop(L), options.tint);
        lua_pop(L, 1);
        options.lit = field_bool(L, 7, "lit", true);
        pitch = field_float(L, 7, "pitch", 0.0f);
    }
    inst.draw(pitch != 0.0f ? mod::place(position, yaw, scale, pitch) : mod::place(position, yaw, scale), options);
    return 0;
}

// inst:node(name) -> x, y, z in the world (as of the last draw)
int l_inst_node(lua_State *L) {
    mod::ModelInstance &inst = check_instance(L, 1);
    const int node = inst.find_node(luaL_checkstring(L, 2));
    if (node < 0) return 0;
    const mod::Mat4 m = inst.node_world(node);
    lua_pushnumber(L, m(0, 3));
    lua_pushnumber(L, m(1, 3));
    lua_pushnumber(L, m(2, 3));
    return 3;
}

// inst:to_world(x, y, z) -> x, y, z: a point of the model (model space, as
// model:bounds() and model:support()) in the world as of the last draw or
// draw_on.
int l_inst_to_world(lua_State *L) {
    const mod::Mat4 m = check_instance(L, 1).node_world(-1);
    const mod::Vec3 p = arg_vec3(L, 2);
    lua_pushnumber(L, m(0, 0) * p.x + m(0, 1) * p.y + m(0, 2) * p.z + m(0, 3));
    lua_pushnumber(L, m(1, 0) * p.x + m(1, 1) * p.y + m(1, 2) * p.z + m(1, 3));
    lua_pushnumber(L, m(2, 0) * p.x + m(2, 1) * p.y + m(2, 2) * p.z + m(2, 3));
    return 3;
}

// Three numbers from a table field ({x, y, z}); false if it is absent.
bool field_vec3(lua_State *L, int table, const char *name, mod::Vec3 &out) {
    lua_getfield(L, table, name);
    const bool present = lua_istable(L, -1);
    if (present) {
        float v[3]{};
        for (int i = 0; i < 3; ++i) {
            lua_rawgeti(L, -1, i + 1);
            v[i] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        out = {v[0], v[1], v[2]};
    }
    lua_pop(L, 1);
    return present;
}

// inst:draw_on(holder, node[, {tint=colour, lit=true, at={x,y,z}, rot={x,y,z}}]):
// draws this instance placed by a node of another (as of the holder's last
// draw): a sword in a hand, a helmet on a head. The holder's scale carries
// over. at (model units, metres for DAO) and rot (degrees about the node's
// own X, then Y, then Z) shift it from the node: a quiver on a back.
// A Dragon Age prop goes on in DAO's own axes, as the game attaches it: its
// root's Z-up to Y-up turn is left out, since the hard point already has it.
int l_inst_draw_on(lua_State *L) {
    mod::ModelInstance &inst = check_instance(L, 1);
    mod::ModelInstance &holder = check_instance(L, 2);
    const int node = holder.find_node(luaL_checkstring(L, 3));
    if (node < 0) return luaL_error(L, "no node %s", lua_tostring(L, 3));
    mod::DrawOptions options;
    mod::Mat4 world = holder.node_world(node);
    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "tint");
        if (!lua_isnil(L, -1)) read_color(L, lua_gettop(L), options.tint);
        lua_pop(L, 1);
        options.lit = field_bool(L, 4, "lit", true);
        mod::Vec3 at{}, rot{};
        const bool has_at = field_vec3(L, 4, "at", at), has_rot = field_vec3(L, 4, "rot", rot);
        if (has_at || has_rot) {
            const auto axis = [](float degrees, float x, float y, float z) {
                const float h = degrees * 3.14159265f / 360.0f;
                return mod::Quat{x * std::sin(h), y * std::sin(h), z * std::sin(h), std::cos(h)};
            };
            const auto mul = [](const mod::Quat &a, const mod::Quat &b) {
                return mod::Quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                                 a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                                 a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                                 a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
            };
            // X first, then Y, then Z: q = qz * qy * qx.
            const mod::Quat q = mul(axis(rot.z, 0, 0, 1), mul(axis(rot.y, 0, 1, 0), axis(rot.x, 1, 0, 0)));
            world = world * mod::compose(at, q, {1.0f, 1.0f, 1.0f});
        }
    }
    const std::vector<mod::ModelNode> &nodes = inst.asset().model.nodes;
    if (!nodes.empty() && nodes[0].name == "dao_root") {
        const mod::Quat r = nodes[0].rotation;
        world = world * mod::compose({}, mod::Quat{-r.x, -r.y, -r.z, r.w}, {1.0f, 1.0f, 1.0f});
    }
    inst.draw(world, options);
    return 0;
}

// inst:animation() -> name (or nil), time, duration
int l_inst_animation(lua_State *L) {
    mod::ModelInstance &inst = check_instance(L, 1);
    const int animation = inst.animation();
    if (animation < 0) lua_pushnil(L);
    else lua_pushstring(L, inst.asset().model.animations[animation].name.c_str());
    lua_pushnumber(L, inst.time());
    lua_pushnumber(L, inst.duration());
    return 3;
}

int l_inst_finished(lua_State *L) {
    lua_pushboolean(L, check_instance(L, 1).finished());
    return 1;
}

int l_inst_speed(lua_State *L) {
    check_instance(L, 1).set_speed(static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_inst_time(lua_State *L) {
    check_instance(L, 1).set_time(static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

// --- world drawing ----------------------------------------------------------

// render.line(x1, y1, z1, x2, y2, z2[, colour[, width=2]])
int l_render_line(lua_State *L) {
    mod::render_line(arg_vec3(L, 1), arg_vec3(L, 4), arg_color(L, 7), opt_float(L, 8, 2.0f));
    return 0;
}

// render.box(x, y, z, sx, sy, sz[, colour[, yaw]]) -- a solid box centred on
// x, y, z with full sizes sx, sy, sz.
// render.sprite(texture, x, y, z, size[, {colour, rotation, frame, grid = {cols, rows}, additive = true}])
// A camera-facing square; frame picks a cell of a flipbook texture (0-based,
// row by row). texture may be nil for a plain square.
int l_render_sprite(lua_State *L) {
    const std::uint32_t texture = static_cast<std::uint32_t>(luaL_optinteger(L, 1, 0));
    const mod::Vec3 centre = arg_vec3(L, 2);
    const float size = static_cast<float>(luaL_checknumber(L, 5));
    float c[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float rotation = 0.0f, u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    bool additive = true;
    if (lua_istable(L, 6)) {
        lua_getfield(L, 6, "colour");
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_getfield(L, 6, "color");
        }
        read_color(L, lua_absindex(L, -1), c);
        lua_pop(L, 1);
        rotation = field_float(L, 6, "rotation", 0.0f);
        additive = field_bool(L, 6, "additive", true);
        lua_getfield(L, 6, "grid");
        int cols = 1, rows = 1;
        if (lua_istable(L, -1)) {
            lua_rawgeti(L, -1, 1);
            cols = std::max(1, static_cast<int>(luaL_optinteger(L, -1, 1)));
            lua_rawgeti(L, -2, 2);
            rows = std::max(1, static_cast<int>(luaL_optinteger(L, -1, 1)));
            lua_pop(L, 2);
        }
        lua_pop(L, 1);
        const int frame = static_cast<int>(field_float(L, 6, "frame", 0.0f)) % (cols * rows);
        const int cell = frame < 0 ? frame + cols * rows : frame;
        u0 = static_cast<float>(cell % cols) / cols;
        v0 = static_cast<float>(cell / cols) / rows;
        u1 = u0 + 1.0f / cols;
        v1 = v0 + 1.0f / rows;
    }
    mod::render_sprite(centre, size, texture, mod::pack_rgba(c[0], c[1], c[2], c[3]), rotation, u0, v0, u1, v1, additive);
    return 0;
}

int l_render_box(lua_State *L) {
    const mod::Vec3 centre = arg_vec3(L, 1);
    const mod::Vec3 size = arg_vec3(L, 4);
    float c[4];
    read_color(L, 7, c);
    const float yaw = opt_float(L, 8, 0.0f);
    static const float kFaces[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const float kCorners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    mod::DrawVertex vertices[24];
    std::uint32_t indices[36];
    const mod::Vec3 light{0.3f, 1.0f, 0.25f};
    for (int f = 0; f < 6; ++f) {
        const mod::Vec3 n{kFaces[f][0], kFaces[f][1], kFaces[f][2]};
        // Two axes across the face.
        const mod::Vec3 a = std::abs(n.y) > 0.5f ? mod::Vec3{1, 0, 0} : mod::Vec3{0, 1, 0};
        const mod::Vec3 b{n.y * a.z - n.z * a.y, n.z * a.x - n.x * a.z, n.x * a.y - n.y * a.x};
        const float shade = 0.55f + 0.45f * std::max(0.0f, (n.x * light.x + n.y * light.y + n.z * light.z) / 1.068f);
        const std::uint32_t rgba = mod::pack_rgba(c[0] * shade, c[1] * shade, c[2] * shade, c[3]);
        for (int k = 0; k < 4; ++k) {
            const float px = (n.x + a.x * kCorners[k][0] + b.x * kCorners[k][1]) * 0.5f * size.x;
            const float py = (n.y + a.y * kCorners[k][0] + b.y * kCorners[k][1]) * 0.5f * size.y;
            const float pz = (n.z + a.z * kCorners[k][0] + b.z * kCorners[k][1]) * 0.5f * size.z;
            vertices[f * 4 + k] = {px, py, pz, (kCorners[k][0] + 1) * 0.5f, (kCorners[k][1] + 1) * 0.5f, rgba};
        }
        const std::uint32_t base = static_cast<std::uint32_t>(f * 4);
        const std::uint32_t q[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        std::copy(q, q + 6, indices + f * 6);
    }
    mod::render_mesh(vertices, 24u, indices, 36u, mod::place(centre, yaw, 1.0f), 0u, c[3] < 0.999f);
    return 0;
}

// render.texture(path) -> id (cached by path)
int l_render_texture(lua_State *L) {
    const std::string text = luaL_checkstring(L, 1);
    const bool dao = text.rfind("dao:", 0) == 0;
    const std::filesystem::path path = dao ? std::filesystem::path(text) : resolve_path(L, 1);
    const std::string key = path.string();
    if (const auto found = g_texture_cache.find(key); found != g_texture_cache.end()) {
        lua_pushinteger(L, found->second);
        return 1;
    }
    mod::Image image;
    if (dao) {
        const std::vector<std::uint8_t> bytes = mod::dao::read(text.substr(4));
        image = mod::dao::decode_dds(bytes.data(), bytes.size());
    } else {
        image = mod::load_image(path);
    }
    const std::uint32_t id = mod::render_create_texture(image);
    if (id == 0u) return luaL_error(L, "could not use image %s", key.c_str());
    g_texture_cache[key] = id;
    lua_pushinteger(L, id);
    return 1;
}

int l_render_camera(lua_State *L) {
    const mod::CameraInfo camera = mod::render_camera();
    if (!camera.valid) return 0;
    lua_createtable(L, 0, 12);
    const auto set = [&](const char *name, float value) {
        lua_pushnumber(L, value);
        lua_setfield(L, -2, name);
    };
    set("x", camera.position.x);
    set("y", camera.position.y);
    set("z", camera.position.z);
    set("fx", camera.forward.x);
    set("fy", camera.forward.y);
    set("fz", camera.forward.z);
    set("rx", camera.right.x);
    set("ry", camera.right.y);
    set("rz", camera.right.z);
    set("ux", camera.up.x);
    set("uy", camera.up.y);
    set("uz", camera.up.z);
    set("near", camera.near_distance);
    set("far", camera.far_distance);
    return 1;
}

// render.far(distance): draw mod geometry out to this distance (0 = the
// game's far plane). For scenes where the game's own world is hidden.
int l_render_far(lua_State *L) {
    mod::render_set_far(static_cast<float>(luaL_checknumber(L, 1)));
    return 0;
}

// render.to_screen(x, y, z) -> sx, sy in HUD coordinates, or nil
int l_render_to_screen(lua_State *L) {
    float x = 0.0f, y = 0.0f;
    if (!mod::render_to_screen(arg_vec3(L, 1), x, y)) return 0;
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    return 2;
}

// render.model_stats() -> text: where model drawing spent its time since
// the last call (models, culled, reused, vertices skinned, milliseconds).
int l_render_model_stats(lua_State *L) {
    lua_pushstring(L, mod::model_draw_stats().c_str());
    return 1;
}

int l_render_stats(lua_State *L) {
    lua_pushstring(L, mod::render_stats().c_str());
    return 1;
}

// --- HUD ----------------------------------------------------------------------

// render.camera_hint(x, y, z): roughly where the scene camera is this frame.
int l_render_camera_hint(lua_State *L) {
    mod::render_camera_hint(arg_vec3(L, 1));
    return 0;
}

// hud.rect(x, y, w, h[, colour])
int l_hud_rect(lua_State *L) {
    mod::hud_rect(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                  static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                  arg_color(L, 5));
    return 0;
}

// hud.image(texture, x, y, w, h[, colour[, u0, v0, u1, v1]])
int l_hud_image(lua_State *L) {
    mod::hud_image(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                   static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                   static_cast<float>(luaL_checknumber(L, 5)), arg_color(L, 6), opt_float(L, 7, 0.0f),
                   opt_float(L, 8, 0.0f), opt_float(L, 9, 1.0f), opt_float(L, 10, 1.0f));
    return 0;
}

int arg_align(lua_State *L, int index) {
    if (lua_isnoneornil(L, index)) return 0;
    const std::string align = luaL_checkstring(L, index);
    if (align == "center" || align == "centre") return 1;
    if (align == "right") return 2;
    return 0;
}

// A HUD font by name: nil / "default", "game" (the game's menu face),
// "game_title" (its big face), "game_small" (its 8 px face). The game's
// faces are there once the game has loaded its font; until then the default
// font draws instead.
int arg_font(lua_State *L, int index) {
    if (lua_isnoneornil(L, index)) return 0;
    const std::string name = luaL_checkstring(L, index);
    int slot = 0;
    if (name == "game") slot = 1;
    else if (name == "game_title" || name == "game_big") slot = 2;
    else if (name == "game_small") slot = 3;
    else if (name != "default") luaL_error(L, "unknown font '%s'", name.c_str());
    if (slot != 0 && !mod::game_font_ready(lua_detail::memory())) return 0;
    return slot;
}

// hud.text(x, y, text[, size=12[, colour[, align[, font]]]])
int l_hud_text(lua_State *L) {
    std::size_t length = 0u;
    const char *text = luaL_tolstring(L, 3, &length);
    const std::string copy(text, length);
    lua_pop(L, 1);
    mod::hud_text(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), copy,
                  opt_float(L, 4, 12.0f), arg_color(L, 5), arg_align(L, 6), arg_font(L, 7));
    return 0;
}

// hud.text_width(text[, size[, font]])
int l_hud_text_width(lua_State *L) {
    lua_pushnumber(L, mod::hud_text_width(luaL_checkstring(L, 1), opt_float(L, 2, 12.0f), arg_font(L, 3)));
    return 1;
}

// hud.font_ready() -> whether the game's font is loaded for "game" text
int l_hud_font_ready(lua_State *L) {
    lua_pushboolean(L, mod::game_font_ready(lua_detail::memory()));
    return 1;
}

// --- sound ---------------------------------------------------------------------

std::shared_ptr<const mod::Sound> check_sound(lua_State *L, int index) {
    return static_cast<SoundBox *>(luaL_checkudata(L, index, kSoundType))->sound;
}

// sound.load(path) or sound.load("dao:bank.fsb/sample"): a Dragon Age sound,
// decoded from the bank in the user's install.
int l_sound_load(lua_State *L) {
    const std::string text = luaL_checkstring(L, 1);
    const bool dao = text.rfind("dao:", 0) == 0;
    const std::filesystem::path path = dao ? std::filesystem::path(text) : resolve_path(L, 1);
    const std::string key = dao ? text : path.string();
    std::shared_ptr<const mod::Sound> sound = g_sound_cache[key].lock();
    if (!sound && dao) {
        const std::size_t slash = text.find('/', 4);
        if (slash == std::string::npos) return luaL_error(L, "dao sounds are \"dao:bank.fsb/sample\"");
        sound = std::make_shared<const mod::Sound>(mod::dao::load_bank_sound(text.substr(4, slash - 4), text.substr(slash + 1)));
        g_sound_cache[key] = sound;
    }
    if (!sound) {
        sound = std::make_shared<const mod::Sound>(mod::load_sound(path));
        g_sound_cache[key] = sound;
    }
    new_box<SoundBox>(L, kSoundType)->sound = sound;
    return 1;
}

// sound.bank("ss_dragon.fsb") -> {sample names}: what a DAO sound bank holds.
int l_sound_bank(lua_State *L) {
    const std::vector<std::string> names = mod::dao::sound_bank_list(luaL_checkstring(L, 1));
    lua_createtable(L, static_cast<int>(names.size()), 0);
    for (std::size_t i = 0; i < names.size(); ++i) {
        lua_pushstring(L, names[i].c_str());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int l_sound_length(lua_State *L) {
    const auto sound = check_sound(L, 1);
    const double frames = sound->channels > 0 ? static_cast<double>(sound->samples.size()) / sound->channels : 0.0;
    lua_pushnumber(L, sound->rate > 0 ? frames / sound->rate : 0.0);
    return 1;
}

// sound.play(sound[, {volume=1, pitch=1, loop=false, x=, y=, z=, near=60, far=1500}]) -> voice
int l_sound_play(lua_State *L) {
    const auto sound = check_sound(L, 1);
    mod::VoiceSettings settings;
    settings.volume = field_float(L, 2, "volume", 1.0f);
    settings.pitch = std::clamp(field_float(L, 2, "pitch", 1.0f), 0.05f, 8.0f);
    settings.loop = field_bool(L, 2, "loop", false);
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "x");
        settings.positional = lua_isnumber(L, -1) != 0;
        lua_pop(L, 1);
    }
    settings.position = {field_float(L, 2, "x", 0.0f), field_float(L, 2, "y", 0.0f), field_float(L, 2, "z", 0.0f)};
    settings.min_distance = field_float(L, 2, "near", settings.min_distance);
    settings.max_distance = field_float(L, 2, "far", settings.max_distance);
    const std::uint32_t voice = mod::audio_play(sound, settings);
    if (voice == 0u) return 0;
    lua_pushinteger(L, voice);
    return 1;
}

int l_sound_stop(lua_State *L) {
    mod::audio_stop(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), opt_float(L, 2, 0.0f));
    return 0;
}

int l_sound_playing(lua_State *L) {
    lua_pushboolean(L, mod::audio_playing(static_cast<std::uint32_t>(luaL_checkinteger(L, 1))));
    return 1;
}

int l_sound_volume(lua_State *L) {
    mod::audio_set_volume(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_sound_pitch(lua_State *L) {
    mod::audio_set_pitch(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_sound_move(lua_State *L) {
    mod::audio_set_position(static_cast<std::uint32_t>(luaL_checkinteger(L, 1)), arg_vec3(L, 2));
    return 0;
}

// sound.music(sound | nil[, volume=1[, fade=1]])
int l_sound_music(lua_State *L) {
    std::shared_ptr<const mod::Sound> sound;
    if (!lua_isnoneornil(L, 1)) sound = check_sound(L, 1);
    mod::audio_music(sound, opt_float(L, 2, 1.0f), opt_float(L, 3, 1.0f));
    return 0;
}

int l_sound_master(lua_State *L) {
    mod::audio_set_master(static_cast<float>(luaL_checknumber(L, 1)));
    return 0;
}

int l_sound_stop_all(lua_State *) {
    mod::audio_stop_all();
    return 0;
}

// dao.root([path]) -> install folder or nil
int l_dao_root(lua_State *L) {
    if (!lua_isnoneornil(L, 1)) mod::dao::set_root(luaL_checkstring(L, 1));
    const std::filesystem::path root = mod::dao::root();
    if (root.empty()) return 0;
    lua_pushstring(L, root.string().c_str());
    return 1;
}

// dao.find(glob[, limit]) -> sorted list of resource names
int l_dao_find(lua_State *L) {
    const lua_Integer limit = luaL_optinteger(L, 2, 200);
    const std::vector<std::string> names = mod::dao::find(luaL_checkstring(L, 1), static_cast<std::size_t>(std::max<lua_Integer>(limit, 0)));
    lua_createtable(L, static_cast<int>(names.size()), 0);
    for (std::size_t i = 0; i < names.size(); ++i) {
        lua_pushstring(L, names[i].c_str());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

// dao.count() -> resources indexed
int l_dao_count(lua_State *L) {
    lua_pushinteger(L, static_cast<lua_Integer>(mod::dao::resource_count()));
    return 1;
}

// --- Dragon Age levels -----------------------------------------------------

constexpr const char *kLevelType = "mod.daolevel";

struct LevelPieceGpu {
    std::uint32_t mesh{0};
    std::uint32_t texture{0};
    std::uint32_t terrain{0};  // render_create_terrain material (0: draw with texture)
    bool blend{false};
    std::uint32_t triangles{0};
};

struct LevelBox {
    std::string name;
    std::vector<LevelPieceGpu> pieces;
    std::vector<std::uint32_t> textures;
    std::vector<std::uint32_t> terrains;  // terrain materials
    std::vector<mod::Vec3> collision;  // level space
    mod::Vec3 min, max;
    std::size_t instances{0}, triangles{0};
    mod::Mat4 world;         // level space -> game
    mod::Mat4 inverse;       // game -> level space
    bool collides{false};
    // Sky (from the area settings): dome, sun and cloud layer, unit sphere in
    // level space, drawn around the camera.
    std::uint32_t sky_dome{0}, sky_sun{0}, sky_clouds{0}, cloud_texture{0};
    bool sky_on{false};
    float wind{0.0f};  // radians about the vertical, from the area settings
    mod::dao::Atmosphere atmosphere;
    void free_sky() {
        for (std::uint32_t *mesh : {&sky_dome, &sky_sun, &sky_clouds}) {
            if (*mesh != 0u) mod::render_free_static(*mesh);
            *mesh = 0u;
        }
        if (cloud_texture != 0u) mod::render_free_texture(cloud_texture);
        cloud_texture = 0u;
    }
    ~LevelBox() {
        free_sky();
        for (const std::uint32_t terrain : terrains) mod::render_free_terrain(terrain);
        for (const LevelPieceGpu &piece : pieces) mod::render_free_static(piece.mesh);
        for (const std::uint32_t texture : textures) mod::render_free_texture(texture);
        if (collides) mod::collision_world().clear();
    }
};

LevelBox &check_level(lua_State *L, int index) { return *static_cast<LevelBox *>(luaL_checkudata(L, index, kLevelType)); }

// Level space (DAO: Z up, metres) to the game: (x, y, z) -> (-x, z, y),
// scaled, turned by yaw about +Y, with level point `from` landing on `to`.
mod::Mat4 level_world(const mod::Vec3 &to, float yaw, float scale, const mod::Vec3 &from) {
    mod::Mat4 axes;
    axes(0, 0) = -1.0f;
    axes(1, 0) = 0.0f;
    axes(2, 0) = 0.0f;
    axes(0, 1) = 0.0f;
    axes(1, 1) = 0.0f;
    axes(2, 1) = 1.0f;
    axes(0, 2) = 0.0f;
    axes(1, 2) = 1.0f;
    axes(2, 2) = 0.0f;
    mod::Mat4 shift;
    shift(0, 3) = -from.x;
    shift(1, 3) = -from.y;
    shift(2, 3) = -from.z;
    return mod::place(to, yaw, scale) * axes * shift;
}

// Inverse of an affine matrix whose 3x3 part is rotation * uniform scale.
mod::Mat4 similarity_inverse(const mod::Mat4 &m) {
    const float s2 = m(0, 0) * m(0, 0) + m(1, 0) * m(1, 0) + m(2, 0) * m(2, 0);
    mod::Mat4 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r(i, j) = m(j, i) / s2;
    for (int i = 0; i < 3; ++i) r(i, 3) = -(r(i, 0) * m(0, 3) + r(i, 1) * m(1, 3) + r(i, 2) * m(2, 3));
    return r;
}

void level_apply_collision(LevelBox &level) {
    std::vector<mod::Vec3> triangles;
    triangles.reserve(level.collision.size());
    for (const mod::Vec3 &p : level.collision) triangles.push_back(mod::transform_point(level.world, p));
    mod::collision_world().set(std::move(triangles));
}

// dao.level(name[, {water=false, vistas=true, collision=true, light={x,y,z}, ambient=0.5,
//                   sky=true, sky_brightness=1, area_light=true, terrain_detail=true, terrain_collision=true}])
int l_dao_level(lua_State *L) {
    mod::dao::LevelOptions options;
    options.water = field_bool(L, 2, "water", false);
    options.vistas = field_bool(L, 2, "vistas", true);
    options.collision = field_bool(L, 2, "collision", true);
    const float ambient = field_float(L, 2, "ambient", 0.5f);
    const bool untextured = field_bool(L, 2, "untextured", false);
    const bool want_sky = field_bool(L, 2, "sky", true);
    const float sky_brightness = field_float(L, 2, "sky_brightness", 1.0f);
    bool light_given = false;
    mod::Vec3 light{0.35f, -0.45f, 0.82f};  // level space, towards the light
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "light");
        if (lua_istable(L, -1)) {
            float v[3];
            for (int i = 0; i < 3; ++i) {
                lua_rawgeti(L, -1, i + 1);
                v[i] = static_cast<float>(luaL_optnumber(L, -1, 0.0));
                lua_pop(L, 1);
            }
            light = {v[0], v[1], v[2]};
            light_given = true;
        }
        lua_pop(L, 1);
    }
    mod::dao::Level level = mod::dao::load_level(luaL_checkstring(L, 1), options);
    const mod::dao::Atmosphere &atmosphere = level.atmosphere;
    // Lit by the area's sun, shadowed sides take the sky's colour.
    mod::Vec3 sun_tint{1.0f, 1.0f, 1.0f}, sky_tint{1.0f, 1.0f, 1.0f};
    if (atmosphere.found && field_bool(L, 2, "area_light", true)) {
        if (!light_given) light = atmosphere.to_sun;
        const auto normalized = [](mod::Vec3 c) {
            const float top = std::max({c.x, c.y, c.z, 1e-3f});
            return mod::Vec3{c.x / top, c.y / top, c.z / top};
        };
        sun_tint = normalized(atmosphere.sun_color);
        sun_tint = {0.4f + 0.6f * sun_tint.x, 0.4f + 0.6f * sun_tint.y, 0.4f + 0.6f * sun_tint.z};
        sky_tint = normalized(atmosphere.sky_light);
    }
    {
        const float length = std::sqrt(light.x * light.x + light.y * light.y + light.z * light.z);
        if (length > 0.0f) light = {light.x / length, light.y / length, light.z / length};
    }
    LevelBox *box = new_box<LevelBox>(L, kLevelType);
    box->name = level.name;
    box->min = level.min;
    box->max = level.max;
    box->instances = level.instances;
    for (const mod::Image &image : level.images) box->textures.push_back(mod::render_create_texture(image));
    // Terrain drawn from its palette and weight masks at full detail (the
    // baked low-detail map stays as the fallback).
    if (field_bool(L, 2, "terrain_detail", true))
        for (const mod::dao::LevelTerrain &t : level.terrains) {
            mod::TerrainMaterial material;
            material.palette = box->textures.at(t.palette);
            material.mask_a = box->textures.at(t.mask_a);
            material.mask_b = box->textures.at(t.mask_b);
            for (int i = 0; i < 8; ++i) material.repeat[i] = t.repeat[i];
            material.inset_u = t.inset_u;
            material.inset_v = t.inset_v;
            material.inner_u = t.inner_u;
            material.inner_v = t.inner_v;
            material.cell_u = t.cell_u;
            material.cell_v = t.cell_v;
            box->terrains.push_back(mod::render_create_terrain(material));
        }
    std::vector<mod::DrawVertex> vertices;
    std::size_t skipped = 0;
    for (const mod::dao::LevelPiece &piece : level.pieces) {
        if (piece.image < 0 && !untextured) {
            skipped += piece.indices.size() / 3u;
            continue;
        }
        vertices.resize(piece.vertices.size());
        for (std::size_t i = 0; i < piece.vertices.size(); ++i) {
            const mod::ModelVertex &v = piece.vertices[i];
            const float d = v.normal.x * light.x + v.normal.y * light.y + v.normal.z * light.z;
            const float lit = (1.0f - ambient) * std::max(0.0f, d);
            vertices[i] = {v.position.x, v.position.y, v.position.z, v.u, v.v,
                           mod::pack_rgba(ambient * sky_tint.x + lit * sun_tint.x, ambient * sky_tint.y + lit * sun_tint.y,
                                          ambient * sky_tint.z + lit * sun_tint.z, 1.0f)};
        }
        LevelPieceGpu gpu;
        gpu.mesh = mod::render_create_static(vertices.data(), vertices.size(), piece.indices.data(), piece.indices.size());
        gpu.texture = piece.image >= 0 && static_cast<std::size_t>(piece.image) < box->textures.size() ? box->textures[piece.image] : 0u;
        gpu.blend = piece.blend;
        if (piece.terrain >= 0 && static_cast<std::size_t>(piece.terrain) < box->terrains.size())
            gpu.terrain = box->terrains[piece.terrain];
        gpu.triangles = static_cast<std::uint32_t>(piece.indices.size() / 3u);
        box->triangles += piece.indices.size() / 3u;
        if (gpu.mesh != 0u) box->pieces.push_back(gpu);
    }
    box->collision = std::move(level.collision);
    // DAO walks characters on a navigation mesh, so its physics leaves gaps in
    // the ground; the terrain itself is added as floor.
    if (options.collision && field_bool(L, 2, "terrain_collision", true))
        for (const mod::dao::LevelPiece &piece : level.pieces)
            if (piece.terrain >= 0)
                for (const std::uint32_t index : piece.indices) box->collision.push_back(piece.vertices[index].position);
    box->atmosphere = atmosphere;
    if (want_sky) {
        mod::SkySettings settings;
        settings.to_sun = atmosphere.to_sun;
        settings.sun_color = atmosphere.sun_color;
        settings.cloud_cover = atmosphere.cloud_cover;
        settings.cloud_sharpness = atmosphere.cloud_sharpness;
        settings.cloud_shade = atmosphere.cloud_shade;
        settings.brightness = sky_brightness;
        const mod::Sky sky = mod::build_sky(settings);
        const auto upload = [](const mod::SkyMesh &mesh) {
            return mod::render_create_static(mesh.vertices.data(), mesh.vertices.size(), mesh.indices.data(), mesh.indices.size());
        };
        box->sky_dome = upload(sky.dome);
        box->sky_sun = upload(sky.sun);
        box->sky_clouds = upload(sky.clouds);
        box->cloud_texture = mod::render_create_texture(sky.cloud_image);
        box->wind = atmosphere.wind_degrees * 3.14159265f / 180.0f;
        box->sky_on = box->sky_dome != 0u;
    }
    box->world = level_world({}, 0.0f, 1.0f, {});
    box->inverse = similarity_inverse(box->world);
    for (const std::string &warning : level.warnings) console_print("level " + level.name + ": " + warning);
    if (skipped != 0u) console_print("level " + level.name + ": " + std::to_string(skipped) + " untextured triangles skipped");
    return 1;
}

// lvl:place(gx, gy, gz, scale[, lx, ly, lz[, yaw]]): level point (lx, ly, lz)
// lands on game point (gx, gy, gz).
int l_level_place(lua_State *L) {
    LevelBox &level = check_level(L, 1);
    const mod::Vec3 to = arg_vec3(L, 2);
    const float scale = static_cast<float>(luaL_checknumber(L, 5));
    mod::Vec3 from{};
    if (!lua_isnoneornil(L, 6)) from = arg_vec3(L, 6);
    const float yaw = opt_float(L, 9, 0.0f);
    if (!(scale > 0.0f)) return luaL_error(L, "scale must be positive");
    level.world = level_world(to, yaw, scale, from);
    level.inverse = similarity_inverse(level.world);
    if (level.collides) level_apply_collision(level);
    return 0;
}

// The player's eye as the camera hint (see render_camera_hint).
void hint_player_camera(lua_State *L) {
    lua_getglobal(L, "game");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    lua_getfield(L, -1, "pos");
    if (lua_pcall(L, 0, 3, 0) == LUA_OK) {
        if (lua_isnumber(L, -3))
            mod::render_camera_hint({static_cast<float>(lua_tonumber(L, -3)), static_cast<float>(lua_tonumber(L, -2)) + 5.0f,
                                     static_cast<float>(lua_tonumber(L, -1))});
        lua_pop(L, 3);
    } else {
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

// The sky around the camera: level orientation, a radius well inside the
// far plane (it writes no depth, so the level still draws over it).
void draw_level_sky(const LevelBox &level) {
    const mod::CameraInfo camera = mod::render_camera();
    if (!camera.valid) return;
    constexpr float kRadius = 600.0f;
    const mod::Mat4 &w = level.world;
    const float scale = std::sqrt(w(0, 0) * w(0, 0) + w(1, 0) * w(1, 0) + w(2, 0) * w(2, 0));
    if (!(scale > 0.0f)) return;
    mod::Mat4 dome;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) dome(r, c) = w(r, c) / scale * kRadius;
    dome(0, 3) = camera.position.x;
    dome(1, 3) = camera.position.y;
    dome(2, 3) = camera.position.z;
    mod::render_static(level.sky_dome, dome, 0u, false, true);
    mod::render_static(level.sky_sun, dome, 0u, true, true);
    // Clouds drift: the layer turns slowly about the vertical.
    static const auto start = std::chrono::steady_clock::now();
    const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    const float turn = std::fmod(t * 0.0035f, 6.2831853f) * (level.wind < 0.0f ? -1.0f : 1.0f);
    mod::Mat4 spin;  // about level Z
    spin(0, 0) = std::cos(turn);
    spin(0, 1) = -std::sin(turn);
    spin(1, 0) = std::sin(turn);
    spin(1, 1) = std::cos(turn);
    mod::render_static(level.sky_clouds, dome * spin, level.cloud_texture, true, true);
}

int l_level_draw(lua_State *L) {
    LevelBox &level = check_level(L, 1);
    hint_player_camera(L);
    if (level.sky_on) draw_level_sky(level);
    for (const LevelPieceGpu &piece : level.pieces) {
        if (piece.terrain != 0u) mod::render_terrain(piece.mesh, level.world, piece.terrain);
        else mod::render_static(piece.mesh, level.world, piece.texture, piece.blend);
    }
    return 0;
}

// lvl:sky([on]) -> whether the sky is drawn (only levels loaded with one)
int l_level_sky(lua_State *L) {
    LevelBox &level = check_level(L, 1);
    if (!lua_isnoneornil(L, 2)) level.sky_on = lua_toboolean(L, 2) != 0 && level.sky_dome != 0u;
    lua_pushboolean(L, level.sky_on);
    return 1;
}

// lvl:collide(on[, replace_game_level = true])
int l_level_collide(lua_State *L) {
    LevelBox &level = check_level(L, 1);
    const bool on = lua_toboolean(L, 2) != 0;
    mod::collision_replace_level(lua_isnoneornil(L, 3) || lua_toboolean(L, 3) != 0);
    if (on) level_apply_collision(level);
    else if (level.collides) mod::collision_world().clear();
    level.collides = on;
    host::game().on_mod_collision_changed(runtime());
    return 0;
}

int push_vec3(lua_State *L, const mod::Vec3 &v) {
    lua_pushnumber(L, v.x);
    lua_pushnumber(L, v.y);
    lua_pushnumber(L, v.z);
    return 3;
}

int l_level_to_game(lua_State *L) { return push_vec3(L, mod::transform_point(check_level(L, 1).world, arg_vec3(L, 2))); }
int l_level_to_level(lua_State *L) { return push_vec3(L, mod::transform_point(check_level(L, 1).inverse, arg_vec3(L, 2))); }

// lvl:raycast(ax, ay, az, bx, by, bz) -> x, y, z, nx, ny, nz (game space) or nil
int l_level_raycast(lua_State *L) {
    check_level(L, 1);
    mod::CollisionHit hit;
    if (!mod::collision_world().segment(arg_vec3(L, 2), arg_vec3(L, 5), hit)) return 0;
    push_vec3(L, hit.point);
    push_vec3(L, hit.normal);
    return 6;
}

// lvl:ground(x, z[, from_y]) -> y of the highest floor below from_y
int l_level_ground(lua_State *L) {
    check_level(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2)), z = static_cast<float>(luaL_checknumber(L, 3));
    const float from = opt_float(L, 4, 100000.0f);
    mod::CollisionHit hit;
    if (!mod::collision_world().segment({x, from, z}, {x, -100000.0f, z}, hit)) return 0;
    lua_pushnumber(L, hit.point.y);
    return 1;
}

int l_level_info(lua_State *L) {
    const LevelBox &level = check_level(L, 1);
    lua_createtable(L, 0, 10);
    lua_pushstring(L, level.name.c_str());
    lua_setfield(L, -2, "name");
    lua_pushinteger(L, static_cast<lua_Integer>(level.instances));
    lua_setfield(L, -2, "instances");
    lua_pushinteger(L, static_cast<lua_Integer>(level.pieces.size()));
    lua_setfield(L, -2, "pieces");
    lua_pushinteger(L, static_cast<lua_Integer>(level.triangles));
    lua_setfield(L, -2, "triangles");
    lua_pushinteger(L, static_cast<lua_Integer>(level.textures.size()));
    lua_setfield(L, -2, "textures");
    lua_pushinteger(L, static_cast<lua_Integer>(level.collision.size() / 3u));
    lua_setfield(L, -2, "collision_triangles");
    const auto vec = [&](const char *name, const mod::Vec3 &v) {
        lua_createtable(L, 3, 0);
        lua_pushnumber(L, v.x);
        lua_rawseti(L, -2, 1);
        lua_pushnumber(L, v.y);
        lua_rawseti(L, -2, 2);
        lua_pushnumber(L, v.z);
        lua_rawseti(L, -2, 3);
        lua_setfield(L, -2, name);
    };
    vec("min", level.min);
    vec("max", level.max);
    if (level.atmosphere.found) {
        lua_pushstring(L, level.atmosphere.skybox.c_str());
        lua_setfield(L, -2, "skybox");
        vec("to_sun", level.atmosphere.to_sun);
        vec("sun_color", level.atmosphere.sun_color);
        lua_pushnumber(L, level.atmosphere.cloud_cover);
        lua_setfield(L, -2, "cloud_cover");
    }
    return 1;
}

// lvl:pieces() -> list of {texture = id, triangles = n, blend = bool}
int l_level_pieces(lua_State *L) {
    const LevelBox &level = check_level(L, 1);
    lua_createtable(L, static_cast<int>(level.pieces.size()), 0);
    for (std::size_t i = 0; i < level.pieces.size(); ++i) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, level.pieces[i].texture);
        lua_setfield(L, -2, "texture");
        lua_pushinteger(L, level.pieces[i].triangles);
        lua_setfield(L, -2, "triangles");
        lua_pushboolean(L, level.pieces[i].blend);
        lua_setfield(L, -2, "blend");
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int l_level_free(lua_State *L) {
    LevelBox &level = check_level(L, 1);
    for (const LevelPieceGpu &piece : level.pieces) mod::render_free_static(piece.mesh);
    for (const std::uint32_t texture : level.textures) mod::render_free_texture(texture);
    level.pieces.clear();
    level.textures.clear();
    level.free_sky();
    level.sky_on = false;
    for (const std::uint32_t terrain : level.terrains) mod::render_free_terrain(terrain);
    level.terrains.clear();
    if (level.collides) mod::collision_world().clear();
    level.collides = false;
    host::game().on_mod_collision_changed(runtime());
    return 0;
}

// --- GFF 3.2 (areas .are, creatures .utc, items .uti...) as Lua tables ----

class Gff3Reader {
public:
    Gff3Reader(lua_State *L, std::vector<std::uint8_t> bytes) : L_(L), b_(std::move(bytes)) {
        if (b_.size() < 56u || std::memcmp(b_.data() + 4, "V3.2", 4) != 0) luaL_error(L, "not a GFF 3.2 file");
        for (int i = 0; i < 12; ++i) h_[i] = u32(8u + 4u * i);
    }
    void push_root() {
        lua_pushstring(L_, std::string(reinterpret_cast<const char *>(b_.data()), 4).c_str());
        push_struct(0u, 0);
    }

private:
    std::uint32_t u32(std::size_t at) const {
        if (at + 4u > b_.size()) luaL_error(L_, "GFF data out of range");
        return static_cast<std::uint32_t>(b_[at]) | (b_[at + 1] << 8) | (b_[at + 2] << 16) | (static_cast<std::uint32_t>(b_[at + 3]) << 24);
    }
    float f32(std::size_t at) const {
        const std::uint32_t bits = u32(at);
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    }
    std::string label(std::uint32_t i) const {
        const std::size_t at = h_[4] + i * 16u;
        if (at + 16u > b_.size()) return "?";
        std::string s(reinterpret_cast<const char *>(b_.data() + at), 16);
        return s.substr(0, s.find('\0'));
    }
    void push_struct(std::uint32_t index, int depth) {
        if (depth > 32) luaL_error(L_, "GFF nesting too deep");
        const std::size_t at = h_[0] + index * 12u;
        const std::uint32_t data = u32(at + 4u), count = u32(at + 8u);
        lua_createtable(L_, 0, static_cast<int>(count) + 1);
        lua_pushinteger(L_, static_cast<lua_Integer>(static_cast<std::int32_t>(u32(at))));
        lua_setfield(L_, -2, "_type");
        for (std::uint32_t k = 0; k < count; ++k) {
            const std::uint32_t field = count == 1u ? data : u32(h_[8] + data + k * 4u);  // field indices
            push_field(field, depth);
        }
    }
    void push_field(std::uint32_t index, int depth) {
        const std::size_t at = h_[2] + index * 12u;
        const std::uint32_t type = u32(at), name = u32(at + 4u);
        const std::size_t d = at + 8u;
        const std::size_t far = h_[6] + u32(d);  // field data
        switch (type) {
        case 0: lua_pushinteger(L_, b_.at(d)); break;
        case 1: lua_pushinteger(L_, static_cast<std::int8_t>(b_.at(d))); break;
        case 2: lua_pushinteger(L_, u32(d) & 0xFFFFu); break;
        case 3: lua_pushinteger(L_, static_cast<std::int16_t>(u32(d) & 0xFFFFu)); break;
        case 4: lua_pushinteger(L_, u32(d)); break;
        case 5: lua_pushinteger(L_, static_cast<std::int32_t>(u32(d))); break;
        case 6:
        case 7: lua_pushinteger(L_, static_cast<lua_Integer>(u32(far) | (static_cast<std::uint64_t>(u32(far + 4u)) << 32))); break;
        case 8: lua_pushnumber(L_, f32(d)); break;
        case 9: {
            std::uint64_t bits = u32(far) | (static_cast<std::uint64_t>(u32(far + 4u)) << 32);
            double v;
            std::memcpy(&v, &bits, 8);
            lua_pushnumber(L_, v);
            break;
        }
        case 10: {
            const std::uint32_t n = u32(far);
            if (far + 4u + n > b_.size()) luaL_error(L_, "GFF string out of range");
            lua_pushlstring(L_, reinterpret_cast<const char *>(b_.data() + far + 4u), n);
            break;
        }
        case 11: {
            const std::uint8_t n = b_.at(far);
            if (far + 1u + n > b_.size()) luaL_error(L_, "GFF resref out of range");
            lua_pushlstring(L_, reinterpret_cast<const char *>(b_.data() + far + 1u), n);
            break;
        }
        case 12: lua_pushinteger(L_, static_cast<std::int32_t>(u32(far + 4u))); break;  // string ref
        case 14: push_struct(u32(d), depth + 1); break;
        case 15: {
            const std::size_t list = h_[10] + u32(d);
            const std::uint32_t n = u32(list);
            lua_createtable(L_, static_cast<int>(std::min<std::uint32_t>(n, 4096u)), 0);
            for (std::uint32_t i = 0; i < n; ++i) {
                push_struct(u32(list + 4u + i * 4u), depth + 1);
                lua_rawseti(L_, -2, static_cast<lua_Integer>(i + 1));
            }
            break;
        }
        case 16:
        case 17: {
            const int n = type == 16 ? 4 : 3;
            lua_createtable(L_, n, 0);
            for (int i = 0; i < n; ++i) {
                lua_pushnumber(L_, f32(far + 4u * i));
                lua_rawseti(L_, -2, i + 1);
            }
            break;
        }
        default: lua_pushnil(L_); break;
        }
        lua_setfield(L_, -2, label(name).c_str());
    }

    lua_State *L_;
    std::vector<std::uint8_t> b_;
    std::uint32_t h_[12]{};
};

// dao.gff3(name) -> file type ("ARE ", "UTC "...), table
int l_dao_gff3(lua_State *L) {
    Gff3Reader reader(L, mod::dao::read(luaL_checkstring(L, 1)));
    reader.push_root();
    return 2;
}

// --- Input ---------------------------------------------------------------------

std::uint32_t button_bit(lua_State *L, int index) {
    static const struct { const char *name; std::uint32_t bit; } kButtons[] = {
        {"select", 0x1u}, {"start", 0x8u}, {"up", 0x10u}, {"right", 0x20u}, {"down", 0x40u}, {"left", 0x80u},
        {"l", 0x100u}, {"r", 0x200u}, {"triangle", 0x1000u}, {"circle", 0x2000u}, {"cross", 0x4000u}, {"square", 0x8000u},
    };
    const char *name = luaL_checkstring(L, index);
    for (const auto &b : kButtons)
        if (std::strcmp(b.name, name) == 0) return b.bit;
    return static_cast<std::uint32_t>(luaL_error(L, "unknown button '%s'", name));
}

// input.buttons() -> the PSP button bits held (also while captured)
int l_input_buttons(lua_State *L) {
    lua_pushinteger(L, static_cast<lua_Integer>(mod_input_buttons()));
    return 1;
}

// input.down(name) -> whether that button is held
int l_input_down(lua_State *L) {
    lua_pushboolean(L, (mod_input_buttons() & button_bit(L, 1)) != 0u);
    return 1;
}

// input.capture(on): while on, the game sees no buttons (for mod menus)
int l_input_capture(lua_State *L) {
    mod_input_capture(lua_toboolean(L, 1) != 0);
    return 0;
}

// input.pointer() -> x, y of the mouse pointer on the HUD (480 x 272) while a
// mod has the pad and the pointer has moved; nil otherwise
int l_input_pointer(lua_State *L) {
    float u = 0.0f, v = 0.0f;
    if (!mod_input_pointer(u, v)) return 0;
    lua_pushnumber(L, u * 480.0f);
    lua_pushnumber(L, v * 272.0f);
    return 2;
}

// input.click() -> x, y of a left click since the last call while a mod has
// the pad; nil if none
int l_input_click(lua_State *L) {
    float u = 0.0f, v = 0.0f;
    if (!mod_input_take_click(u, v)) return 0;
    lua_pushnumber(L, u * 480.0f);
    lua_pushnumber(L, v * 272.0f);
    return 2;
}

int l_dt(lua_State *L) {
    lua_pushnumber(L, g_dt);
    return 1;
}

const luaL_Reg kModelFunctions[] = {
    {"load", guarded<l_model_load>},
    {"retarget", guarded<l_model_retarget>},
    {nullptr, nullptr},
};

const luaL_Reg kDaoFunctions[] = {
    {"root", guarded<l_dao_root>},
    {"find", guarded<l_dao_find>},
    {"count", guarded<l_dao_count>},
    {"level", guarded<l_dao_level>},
    {"gff3", guarded<l_dao_gff3>},
    {nullptr, nullptr},
};

const luaL_Reg kLevelMethods[] = {
    {"place", guarded<l_level_place>},
    {"draw", guarded<l_level_draw>},
    {"collide", guarded<l_level_collide>},
    {"sky", guarded<l_level_sky>},
    {"to_game", guarded<l_level_to_game>},
    {"to_level", guarded<l_level_to_level>},
    {"raycast", guarded<l_level_raycast>},
    {"ground", guarded<l_level_ground>},
    {"info", guarded<l_level_info>},
    {"pieces", guarded<l_level_pieces>},
    {"free", guarded<l_level_free>},
    {nullptr, nullptr},
};

const luaL_Reg kModelMethods[] = {
    {"instance", guarded<l_model_instance>},
    {"animations", guarded<l_model_animations>},
    {"nodes", guarded<l_model_nodes>},
    {"info", guarded<l_model_info>},
    {"bounds", guarded<l_model_bounds>},
    {"support", guarded<l_model_support>},
    {nullptr, nullptr},
};

const luaL_Reg kInstanceMethods[] = {
    {"play", guarded<l_inst_play>},
    {"update", guarded<l_inst_update>},
    {"draw", guarded<l_inst_draw>},
    {"node", guarded<l_inst_node>},
    {"to_world", guarded<l_inst_to_world>},
    {"draw_on", guarded<l_inst_draw_on>},
    {"animation", guarded<l_inst_animation>},
    {"finished", guarded<l_inst_finished>},
    {"speed", guarded<l_inst_speed>},
    {"time", guarded<l_inst_time>},
    {nullptr, nullptr},
};

const luaL_Reg kRenderFunctions[] = {
    {"line", guarded<l_render_line>},
    {"box", guarded<l_render_box>},
    {"sprite", guarded<l_render_sprite>},
    {"texture", guarded<l_render_texture>},
    {"camera", guarded<l_render_camera>},
    {"far", guarded<l_render_far>},
    {"to_screen", guarded<l_render_to_screen>},
    {"stats", guarded<l_render_stats>},
    {"model_stats", guarded<l_render_model_stats>},
    {"camera_hint", guarded<l_render_camera_hint>},
    {nullptr, nullptr},
};

const luaL_Reg kInputFunctions[] = {
    {"buttons", guarded<l_input_buttons>},
    {"down", guarded<l_input_down>},
    {"capture", guarded<l_input_capture>},
    {"pointer", guarded<l_input_pointer>},
    {"click", guarded<l_input_click>},
    {nullptr, nullptr},
};

const luaL_Reg kHudFunctions[] = {
    {"rect", guarded<l_hud_rect>},
    {"image", guarded<l_hud_image>},
    {"text", guarded<l_hud_text>},
    {"text_width", guarded<l_hud_text_width>},
    {"font_ready", guarded<l_hud_font_ready>},
    {nullptr, nullptr},
};

const luaL_Reg kSoundFunctions[] = {
    {"load", guarded<l_sound_load>},
    {"bank", guarded<l_sound_bank>},
    {"length", guarded<l_sound_length>},
    {"play", guarded<l_sound_play>},
    {"stop", guarded<l_sound_stop>},
    {"playing", guarded<l_sound_playing>},
    {"volume", guarded<l_sound_volume>},
    {"pitch", guarded<l_sound_pitch>},
    {"move", guarded<l_sound_move>},
    {"music", guarded<l_sound_music>},
    {"master", guarded<l_sound_master>},
    {"stop_all", guarded<l_sound_stop_all>},
    {nullptr, nullptr},
};

void make_type(lua_State *L, const char *name, const luaL_Reg *methods, lua_CFunction gc) {
    luaL_newmetatable(L, name);
    if (methods != nullptr) {
        lua_newtable(L);
        luaL_setfuncs(L, methods, 0);
        lua_setfield(L, -2, "__index");
    }
    lua_pushcfunction(L, gc);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
}

void set_global_library(lua_State *L, const char *name, const luaL_Reg *functions) {
    lua_newtable(L);
    luaL_setfuncs(L, functions, 0);
    lua_setglobal(L, name);
}

} // namespace

void open_media_api(lua_State *L) {
    // `game` is on the top of the stack.
    lua_pushcfunction(L, l_dt);
    lua_setfield(L, -2, "dt");
    make_type(L, kModelType, kModelMethods, gc_box<ModelBox>);
    make_type(L, kInstanceType, kInstanceMethods, gc_box<InstanceBox>);
    make_type(L, kSoundType, nullptr, gc_box<SoundBox>);
    make_type(L, kLevelType, kLevelMethods, gc_box<LevelBox>);
    set_global_library(L, "model", kModelFunctions);
    set_global_library(L, "render", kRenderFunctions);
    set_global_library(L, "hud", kHudFunctions);
    set_global_library(L, "sound", kSoundFunctions);
    set_global_library(L, "dao", kDaoFunctions);
    set_global_library(L, "input", kInputFunctions);
}

void media_api_frame(psprecomp::Runtime &) {
    const auto now = std::chrono::steady_clock::now();
    if (g_last_frame.time_since_epoch().count() != 0) {
        const float seconds = std::chrono::duration<float>(now - g_last_frame).count();
        g_dt = std::clamp(seconds, 0.0f, 0.1f);
    }
    g_last_frame = now;
    mod::render_begin_frame();
    const mod::CameraInfo camera = mod::render_camera();
    if (camera.valid) mod::audio_set_listener(camera.position, camera.right);
}

void media_api_reset() {
    mod_input_capture(false);
    mod::audio_stop_all();
    mod::audio_set_master(1.0f);
    mod::render_reset();
    mod::game_font_forget();
    g_texture_cache.clear();
    g_model_cache.clear();
    g_sound_cache.clear();
}

} // namespace vcs::lua_detail
