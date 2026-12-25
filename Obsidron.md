# Obsidron (Obsidronium / Obsidian Core) Language Reference

> **Audience**: AI coding agents, compiler engineers, and game/application developers generating or maintaining `.obs` source files for **Obsidian Core** (**Obsidronium**).

---

## 1. Overview

**Obsidron** (also referred to as **Obsidronium**, file extension `.obs`, runtime `_VERSION == "Obsidronium 1.0 (Obsidian Core)"`) is a statically-transpilable, garbage-collected scripting and systems language implemented in C99 (`src/obsidian_core.c`, `src/obsidronium_runtime.h`).

Key characteristics:
- **Dual block syntax**: Supports both **indentation-based blocks** (`:` + indent/dedent, Python-style) and **`end`-delimited blocks** (`then ... end`, `do ... end`, `function ... end`).
- **Optional strict type annotations**: `int`, `float`, `str`, `bool` on variable declarations, function parameters, and `struct` / `class` fields.
- **Native data structures**: 1-indexed hybrid array/hash tables (`{...}`), dense `struct` / `class` definitions with single inheritance and `self` methods, first-class closures, and coroutines.
- **Multiple execution backends**:
  - **JIT / Bytecode VM** (`src/obsidian_jit.h`, `obsidian_project_open` / `obsidian_project_step` / `obsidian_project_exec` for embedded Studio apps on Android & desktop).
  - **C99 Transpiler / AOT** (`obsidian --emit-c`, `obsidian --aot`, `obsidian file.obs`).
- **Built-in Batteries**: 2D Canvas graphics, 3D Studio Scene SDK (`scripts/obsidian_sdk.obs`), 2D physics/entity engine (`engine`), procedural & WAV audio (`audio`), TCP/UDP sockets (`net`/`socket`), HTTP/HTTPS (`http`), WebSockets (`websocket`), JSON, crypto hashes, FFI (`ffi`), filesystem (`fs`), and path utilities (`path`).

---

## 2. Lexical Rules & Comments

### 2.1 Identifiers & Case Sensitivity
- Identifiers start with `[A-Za-z_]` followed by `[A-Za-z0-9_]`.
- Case-sensitive.

### 2.2 Comments
- **Single-line comment**: `-- comment until end of line`
- **Multi-line (long) comment**: `--[[ multi-line comment ]]` or `--[=[ ... ]=]` (any matching `=` count).

### 2.3 Literals
- **Nil**: `nil`
- **Booleans**: `true`, `false` (only `nil` and `false` are falsy; `0`, `0.0`, and `""` are truthy)
- **Numbers**:
  - Integer literals (`42`, `0xFF`) produce `int64_t` (`LC_INTEGER`) when no decimal point or exponent is present.
  - Floating literals (`3.14`, `1e-5`, `0x1.8p1`) produce `double` (`LC_NUMBER`).
- **Strings**:
  - Single quotes `'hello'`, double quotes `"hello"`, or long bracket strings `[[multi\nline]]`, `[=[raw]=]`.
  - Escape sequences: `\n`, `\r`, `\t`, `\a`, `\b`, `\f`, `\v`, `\\`, `\'`, `\"`, `\xHH`, `\DDD` (decimal byte).

### 2.4 Reserved Keywords
```text
nil      true     false    func     function  local    global
end      if       then     elseif   elif      else     while
do       for      in       repeat   until     return   break
goto     and      or       not      struct    class
```

Contextual type keywords (recognized before an identifier in declarations, parameters, and struct/class fields):
```text
int      float    str      bool
```

---

## 3. Variables, Scoping & Type Annotations

### 3.1 Scoping Rules
- **Implicit assignment** (`x = 10`): Assigns to an existing local/upvalue if found, otherwise creates/writes a **global** variable (in the top-level or module environment).
- **Explicit global** (`global x, y = 1, 2`): Forces global scope even inside nested blocks or functions.
- **Explicit local** (`local x = 10`): Creates a block-scoped local variable.
- **Typed declaration** (`int x = 10`, `float dt = 0.016`, `str name = "hero"`, `bool alive = true`): Automatically declares a **local** variable (or top-level variable) constrained to that type.
  - `local int x = 5` is also valid.
- **Compile-time constant** (`local pi <const> = 3.14159`): Verified during parsing/checking; reassigning raises a compile-time error.

### 3.2 Strict Runtime Types
| Annotation | Runtime Kind | Coercion / Validation Behavior |
|---|---|---|
| `int` | `LC_INTEGER` | Accepts integer or integral float; truncates/converts or errors on incompatible types. |
| `float` | `LC_NUMBER` | Accepts numeric values (`int` or `float`) stored as `double`. |
| `str` | `LC_STRING` | Requires string value. |
| `bool` | `LC_BOOL` | Coerces/validates boolean value. |
| *(omitted)* | Dynamic | Holds any `LcValue` (`nil`, `bool`, `number`, `integer`, `string`, `table`, `function`, `struct`, etc.). |

### 3.3 Multiple Assignment & Compound Operators
```obs
a, b = 10, 20
a, b = b, a

x += 5
x -= 2
x *= 3
x /= 2
x %= 4
```
Supported compound assignment operators: `+=`, `-=`, `*=`, `/=`, `%=`. (Target can be any assignable lvalue: variable, `t.field`, `t[idx]`, `self.hp`.)

---

## 4. Operators & Precedence

From lowest to highest precedence:
1. `or` (logical OR, short-circuiting, returns last evaluated operand)
2. `and` (logical AND, short-circuiting, returns last evaluated operand)
3. `<`, `<=`, `>`, `>=`, `==`, `~=` (relational; note `~=` is not-equal)
4. `|` (bitwise OR)
5. `~` (bitwise XOR)
6. `&` (bitwise AND)
7. `<<`, `>>` (bitwise left/right shift)
8. `..` (string concatenation, right-associative; coerces numbers)
9. `+`, `-` (addition, subtraction)
10. `*`, `/`, `//`, `%` (multiplication, float division, floor division, modulo)
11. Unary `not`, `-`, `#` (length of string or array part of table), `~` (bitwise NOT)
12. `^` (exponentiation, right-associative)

---

## 5. Control Flow

Both **colon + indentation** and **`then`/`do` ... `end`** forms are first-class and may be mixed across different statements (do not mix `:` and `end` in the same `if`/`while`/`for` header).

### 5.1 Conditionals
```obs
-- Indentation style (recommended)
if hp <= 0:
    alive = false
elif hp < 25:
    warn("Low health")
else:
    alive = true

-- Classic end-delimited style
if hp <= 0 then
    alive = false
elseif hp < 25 then
    warn("Low health")
else
    alive = true
end
```
Both `elif` and `elseif` are accepted in either style.

### 5.2 Loops
```obs
-- While loop
while running:
    step(0.016)

-- Numeric for loop: for var = start, stop [, step]
for i = 1, 10:
    print(i)

for i = 10, 1, -1:
    print(i)

-- Generic for loop
for k, v in pairs(tbl):
    print(k, v)

for i, item in ipairs(arr):
    print(i, item)

-- Repeat-until (always executes at least once)
repeat
    n -= 1
until n <= 0
```
- Use `break` to exit the innermost loop.
- Labels and jumps: `::label_name::` and `goto label_name`.

---

## 6. Functions & Closures

- Declared with `func` or `function`:
```obs
func add(int a, int b):
    return a + b

local func helper(x):
    return x * 2

-- Classic end-delimited
function mul(a, b)
    return a * b
end

-- Anonymous / lambda
cb = func(float dt):
    elapsed += dt
```
- **Method definition**: `func obj:method(arg): ...` automatically prepends an implicit `self` parameter.
- **Method call**: `obj:method(arg)` passes `obj` as the first argument (`self`).
- **Colon disambiguation**: Note that `if cond:` / `func f():` / `class Foo:` use `:` for blocks, whereas `obj:method(...)` uses `:` for method calls (followed by `(`, `{`, or string literal).
- **Varargs**: `func sum(...):` collects extra arguments (`...` and `select('#', ...)`).
- **Multiple return values**: `return a, b, c`. Parentheses `(f())` truncate to one value.

---

## 7. Tables

Tables (`{}`) are 1-indexed associative arrays/maps with optional metatables.
```obs
arr = {10, 20, 30}        -- #arr == 3, arr[1] == 10
vec = {x = 1.0, y = 2.0}  -- vec.x == 1.0, vec["y"] == 2.0
dyn = {[keyExpr] = val}
```
Metatables are supported via `setmetatable(t, mt)` and `getmetatable(t)`.

---

## 8. Structs & Classes

Obsidron supports native `struct` and `class` declarations with typed fields, default values, single inheritance, and bound `self` methods.

```obs
struct Vec2:
    float x = 0.0
    float y = 0.0

    func len():
        return math.sqrt(self.x * self.x + self.y * self.y)

class Entity:
    str name = "Entity"
    float hp = 100.0

    func damage(float amount):
        self.hp -= amount

class Player(Entity):
    int score = 0

    func add_score(int pts):
        self.score += pts
```

### Instantiation
Call the struct/class name like a constructor, optionally passing a table of initial field overrides:
```obs
p = Player({name = "Hero", score = 10})
p:damage(15.0)
print(p.name, p.hp, p.score)
```
- Empty body placeholder: `pass` is valid inside an otherwise empty `struct`/`class` body.
- Inherited classes copy/extend parent fields and methods; subclass methods override parent methods of the same name.

---

## 9. Modules (`require`)

```obs
snake_mod = require("scripts.snake")
json = require("json")
```
- Dots in module names map to directory separators (`scripts.snake` -> `scripts/snake.obs` or `scripts/snake.lua`).
- Built-in modules (`json`, `math`, `string`, `text`, `table`, `bit`, `bit32`, `utf8`, `io`, `os`, `fs`, `path`, `time`, `vec`, `net`, `socket`, `http`, `websocket`, `audio`, `engine`, `hex`, `base64`, `url`, `hash`, `ffi`, `coroutine`) are preloaded globally and in `package.loaded`.

---

## 10. Core Built-in Globals

| Function | Description |
|---|---|
| `print(...)` | Prints tab-separated `tostring()` representations followed by newline (captured in Studio Output console). |
| `warn(...)` | Emits warning text to stderr / Studio console. |
| `type(v)` | Returns `"nil"`, `"boolean"`, `"number"`, `"string"`, `"table"`, `"function"`, `"userdata"`, `"thread"`, `"struct"`. |
| `tostring(v)` / `tonumber(v [, base])` | Value conversion. |
| `assert(cond [, msg])` / `error(msg [, level])` | Assertions and error raising. |
| `pcall(fn, ...)` / `xpcall(fn, errh, ...)` | Protected calls returning `ok, res_or_err, ...`. |
| `select(index_or_hash, ...)` | Vararg inspection. |
| `pairs(t)` / `ipairs(t)` / `next(t [, k])` | Table iteration. |
| `rawget(t, k)` / `rawset(t, k, v)` / `rawequal(a, b)` / `rawlen(v)` | Bypass metatables. |
| `setmetatable(t, mt)` / `getmetatable(t)` | Metatable management. |
| `collectgarbage([opt [, arg]])` / `gcinfo()` | Incremental GC control. |
| `require(modname)` | Module loader. |
| `unpack(list [, i [, j]])` | Alias for `table.unpack`. |
| `_G`, `_VERSION` | Global table and `"Obsidronium 1.0 (Obsidian Core)"`. |

---

## 11. Built-in 2D Canvas & Project Lifecycle API

When running inside **Obsidian Core Studio** (2D project or HUD overlay on top of a 3D project), the runtime drives these optional global callbacks each frame:

```obs
func update(float dt):
    -- Called every frame with delta time in seconds
    pass

func draw():
    -- Called every frame to emit 2D draw commands (coordinates in screen pixels)
    pass

func on_touch(int id, float x, float y, bool down):
    -- Called on touch down / move / up events
    pass
```

### 2D Drawing & Screen Functions
All color components `r, g, b, a` are floats in `[0.0, 1.0]`. Coordinates are in screen pixels `(0, 0)` at top-left.

| Function | Signature |
|---|---|
| `screen_width()` | Returns current viewport width in pixels (`int`). |
| `screen_height()` | Returns current viewport height in pixels (`int`). |
| `clear_screen([r, g, b [, a]])` | Clears draw list and sets background color. |
| `scene_reset()` | Clears accumulated draw commands (`engine.reset_scene()`). |
| `draw_rect(x, y, w, h [, r, g, b, a [, rot_deg]])` | Draws filled rectangle. |
| `draw_rect_outline(x, y, w, h [, thickness, r, g, b, a [, rot_deg]])` | Draws rectangle outline. |
| `draw_round_rect(x, y, w, h [, radius, r, g, b, a [, rot_deg]])` | Draws rounded rectangle. |
| `draw_circle(cx, cy, radius [, r, g, b, a])` | Draws filled circle centered at `(cx, cy)`. |
| `draw_circle_outline(cx, cy, radius [, thickness, r, g, b, a])` | Draws circle outline. |
| `draw_line(x1, y1, x2, y2 [, thickness, r, g, b, a])` | Draws a line segment. |
| `set_font(name)` | Sets text font (`"default"`, `"bold"`, `"mono"`, or custom path). |
| `set_text_align(align)` | Sets horizontal alignment: `"left"`, `"center"`, `"right"`. |
| `draw_text(str, x, y [, size, r, g, b, a])` | Draws UTF-8 text. |
| `load_sprite(path)` | Loads PNG/JPEG sprite metadata and returns integer `sprite_id`. |
| `draw_sprite(sprite_id, x, y [, w, h, rot_deg])` | Draws a loaded sprite. |

---

## 12. 3D Engine SDK (`scripts/obsidian_sdk.obs`)

3D projects in Obsidian Core Studio combine a `scene.json` scene tree with `scripts/obsidian_sdk.obs` and `main.obs`.

### Standard 3D Entry Point (`main.obs`)
```obs
json = require("json")
sdk = require("scripts.obsidian_sdk")
scene = sdk.Scene()
world = scene:GetNode("World3D")

sdk.load_scene("scene.json", world)
require("scripts.game")

func update(float dt):
    scene:step(dt)
```

### Node Classes (`scene.json` & `sdk.Node.new`)
- **3D Geometry**: `Box`, `Wedge`, `Sphere`, `Cylinder`, `Plane`, `GltfModel`
- **Containers / Physics / Scene**: `Model`, `Folder`, `StaticBody3D`, `RigidBody3D`, `CollisionBox`, `CollisionSphere`, `Area3D`, `Camera3D`, `DirectionalLight3D`, `PointLight3D`, `Script`

### Node Properties (Exposed in Obsidronium Scripts)
- `node.Name` (`str`), `node.ClassName` (`str`)
- `node.Position` (`Vector3.new(x, y, z)` -> `.X`, `.Y`, `.Z`)
- `node.Size` (`Vector3.new(x, y, z)` -> `.X`, `.Y`, `.Z`)
- `node.Rotation` (`Vector3.new(rx, ry, rz)` in degrees)
- `node.Color` (`Color3.new(r, g, b)` in `[0, 1]` or `Color3.fromRGB(r, g, b)` in `[0, 255]`)
- `node.Material` (`"Plastic"`, `"SmoothPlastic"`, `"Metal"`, `"Neon"`, `"Wood"`, `"Glass"`, etc.)
- `node.Transparency` (`float` in `[0, 1]`)
- `node.Collidable` (`bool`), `node.Static` (`bool`)
- `node.AnimPath` (`str`), `node.AnimAutoPlay` (`bool`), `node.AnimLoop` (`bool`)

### Methods & Signals
- `parent:FindFirstChild(name)` / `parent:GetChildren()` / `node:Destroy()`
- `sdk.Node.new(className, parent)`
- `scene.OnUpdate:Connect(func(float dt): ...)`
- `sdk.load_animation(path)` / `sdk.play_animation(node, path [, loop])` / `sdk.stop_animation(node)`
  - Plays `.anim.json` keyframe clips (`{"name": "...", "loop": true, "keyframes": [{"t":0, "px":0, "py":2, "pz":0, "rx":0, "ry":0, "rz":0, "sx":2, "sy":2, "sz":2}]}`).
  - Imported `GltfModel` nodes (`.glb` / `.gltf`) support embedded skeletal/node animation clips edited directly in the Studio Animator (`modelPath`, `modelAnimIndex`, `animAutoPlay`, `animLoop`).

---

## 13. Standard Libraries Reference

### 13.1 `math`
- Constants: `math.pi`, `math.huge`, `math.maxinteger`, `math.mininteger`
- Functions: `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sinh`, `cosh`, `tanh`, `exp`, `log`, `pow`, `sqrt`, `floor`, `ceil`, `abs`, `deg`, `rad`, `min`, `max`, `fmod`, `modf`, `frexp`, `ldexp`, `random([m [, n]])`, `randomseed(x)`, `tointeger(x)`, `type(x)`, `ult(m, n)`

### 13.2 `string` & `text`
- `string`: `len`, `sub`, `upper`, `lower`, `rep`, `byte`, `char`, `reverse`, `format`, `find`, `match`, `gmatch`, `gsub`
- `text`: `trim`, `ltrim`, `rtrim`, `reverse`, `capitalize`, `title`, `swapcase`, `startswith(s, p)`, `endswith(s, p)`, `contains(s, p)`, `find(s, p [, at])`, `count(s, p [, at])`, `split(s, sep)`, `join(tbl [, sep])`, `replace(s, from, to [, limit])`, `lpad(s, w [, ch])`, `rpad(s, w [, ch])`, `center(s, w [, ch])`, `repeat(s, n)`

### 13.3 `table`
- `insert`, `remove`, `concat`, `pack`, `unpack`, `move`, `sort`

### 13.4 `bit` & `bit32`
- `bit`: `tobit`, `bnot`, `bswap`, `band`, `bor`, `bxor`, `lshift`, `rshift`, `arshift`, `rol`, `ror`, `tohex`
- `bit32`: `bnot`, `band`, `bor`, `bxor`, `btest`, `lshift`, `rshift`, `arshift`, `lrotate`, `rrotate`, `extract`, `replace`

### 13.5 `utf8`
- `char`, `len`, `codepoint`, `offset`, `codes`

### 13.6 `json`, `hex`, `base64`, `url`, `hash`
- `json.encode(val)` / `json.decode(str)` (returns `val` or `nil, err`)
- `hex.encode(s [, "upper"])` / `hex.decode(s)`
- `base64.encode(s)` / `base64.decode(s)`
- `url.encode(s)` / `url.decode(s)` / `url.queryencode(s)` / `url.querydecode(s)` / `url.parse(s)` / `url.build(tbl)`
- `hash`: `crc32`, `adler32`, `fnv1a`, `djb2`, `sha256`, `sha256raw`, `hmac_sha256(key, msg)`

### 13.7 `io`, `os`, `fs`, `path`, `time`
- `io`: `open`, `close`, `flush`, `input`, `output`, `lines`, `read`, `write`, `type`, `tmpfile`, `popen`
- `os`: `clock`, `time`, `date`, `difftime`, `getenv`, `remove`, `rename`, `tmpname`, `execute`, `exit`, `setlocale`
- `fs`: `stat`, `exists`, `isfile`, `isdir`, `size`, `modified`, `list`, `listdir`, `getcwd`, `mkdir`, `mkdirs`, `rmdir`, `chdir`, `remove`, `rename`, `readfile`, `writefile`, `appendfile`, `copyfile`, `touch`
- `path`: `basename`, `dirname`, `extension`, `ext`, `stem`, `join(...)`, `isabsolute`, `normalize`, `absolute`
- `time`: `now`, `monotonic`, `ticks`, `millis`, `sleep(sec)`, `iso([ts])`, `localiso([ts])`, `parts([ts])`, `localparts([ts])`

### 13.8 `vec` (2D Vector Helpers)
- `vec.add(x1, y1, x2, y2)`, `sub`, `mul`, `dot`, `cross`, `distance`, `distance2`, `lerp(x1, y1, x2, y2, t)`
- `vec.length(x, y)`, `length2`, `normalize`, `scale(x, y, s)`, `perpendicular`, `angle`, `rotate(x, y, rad)`, `clamp(x, y, maxLen)`, `reflect(x, y, nx, ny)`

### 13.9 `engine` (2D Entity & Physics World)
- World: `engine.world()`, `engine.update(w, dt)`, `engine.pause(w)`, `engine.resume(w)`, `engine.clear(w)`, `engine.set_gravity(w, gx, gy)`, `engine.camera(w [, x, y, zoom])`, `engine.world_to_screen(w, x, y)`, `engine.screen_to_world(w, x, y)`
- Entities: `engine.create(w [, name, x, y])` / `entity`, `find(w, id)`, `destroy(w, id)`, `list(w)`, `ids(w)`, `count(w)`, `set_position`, `set_velocity`, `set_size`, `translate`, `set_rotation`, `rotate`, `set_scale`, `set_angular_velocity`, `set_active`, `set_color`, `set_body(e, opts)`, `set_sprite(e, tex [, w, h])`, `load_texture(path)`
- Collisions & Tags: `intersects(a, b)`, `collisions(w, e)`, `bounds(e)`, `add_component`, `get_component`, `remove_component`, `add_tag`, `remove_tag`, `has_tag`
- Input & Overlay: `is_key_down`, `is_key_pressed`, `mouse_pos`, `is_mouse_down`, `is_mouse_clicked`, `touch_pos`, `inject_key`, `inject_mouse`, `inject_touch`, `clear_input`, `text`, `clear_text`

### 13.10 `audio` (PCM / WAV / Synthesis)
- Constructors: `audio.silence(sec [, rate, ch])`, `audio.tone(freq, sec [, opts])` (`waveform`: `"sine"|"square"|"saw"|"triangle"|"noise"`, `amplitude`, `attack`, `release`, `pan`, `sample_rate`, `channels`), `audio.load(wav_path)`, `audio.mix(...)`
- Buffer methods & functions: `save(path [, "float"])`, `info()`, `frames()`, `channels()`, `sample_rate()`, `duration()`, `get(frame, ch)`, `set(frame, ch, val)`, `gain(g)`, `fade(in_sec, out_sec)`, `normalize([peak])`, `lowpass(hz)`, `highpass(hz)`, `delay(sec, feedback, wet)`, `resample(rate)`, `play()`, `stop()`, `wait()`, `playback_available()`

### 13.11 `net` / `socket`, `http`, `websocket`
- `net` / `socket`: `tcp()`, `udp()`, `connect(host, port)`, `bind(host, port)`, `select(read_list, write_list, timeout)`, `resolve(host)`, `addresses(host)`, `gethostname()`
  - Socket methods: `connect`, `bind`, `listen`, `accept`, `send`, `receive`/`recv`, `sendto`, `receivefrom`/`recvfrom`, `close`, `settimeout`, `setoption`, `getsockname`, `getpeername`, `shutdown`
- `http`: `http.get(url)`, `http.post(url [, body, content_type])`, `http.request(url [, method, body, content_type])`, `http.tls_available()`, `http.setca(path)`, `http.setverify(bool)` -> returns `body, status, headers` (or `nil, err`)
- `websocket`: `websocket.connect("ws://..." | "wss://...")`, `websocket.listen(host, port [, opts])`
  - Methods: `accept()`, `send(data [, "text"|"binary"])`, `receive()` / `recv()`, `ping([data])`, `pong([data])`, `close([code])`, `settimeout(sec)`

### 13.12 `coroutine` & `ffi`
- `coroutine`: `create(fn)`, `resume(co, ...)`, `yield(...)`, `wrap(fn)`, `status(co)`, `running()`, `isyieldable()`
- `ffi` (runtime `libffi`): `lib = ffi.open(path)`, `ffi.call(lib, symbol, "ret(arg1,arg2,...)", ...)`, `ffi.close(lib)`
  - Supported FFI types: `void`, `bool`, `int8`, `uint8`, `int16`, `uint16`, `int32`/`int`, `uint32`/`uint`, `int64`, `uint64`, `float`, `double`, `pointer`/`ptr`, `string`, `size_t`, `ptrdiff_t`

---

## 14. CLI & Embedding C API

### CLI (`obsidian`)
```sh
obsidian script.obs                  # JIT compile and run
obsidian --check script.obs          # Syntax & const check only
obsidian --emit-c script.obs -o a.c  # Emit standalone C99 source
obsidian --aot script.obs -o app     # Ahead-of-time native binary
```

### C Embedding API (`src/obsidian_core.h`)
```c
char *obsidian_compile_c(const char *source, const char *filename, char **error_message);
int   obsidian_check(const char *source, const char *filename, char **error_message);

/* Embedded project runtime (compile with -DOBSIDIAN_EMBEDDED_RUNTIME) */
void *obsidian_project_open(const char *root_path, char **error_message);
char *obsidian_project_step(void *project, double dt);
char *obsidian_project_exec(void *project, const char *code);
void  obsidian_project_set_viewport(void *project, int width, int height);
void  obsidian_project_touch(void *project, int id, double x, double y, int down);
void  obsidian_project_close(void *project);
void  obsidian_free(void *memory);
```

---

## 15. Best Practices for AI Agents Writing Obsidron Code

1. **Prefer indentation-based blocks** (`func`, `if ...:`, `elif ...:`, `else:`, `for ...:`, `while ...:`, `struct Name:`, `class Name:`) to match all built-in Obsidian Core Studio templates.
2. **Use strict types (`int`, `float`, `str`, `bool`)** on numeric/hot-loop variables and class fields for clearer intent and better C/JIT code generation.
3. **Remember 1-based indexing** on tables (`for i = 1, #list:`), `~= ` for inequality, and `..` for string concatenation (`tostring(val)` when joining numbers).
4. **3D Studio physics**: When writing custom 3D controllers (`scripts/player.obs`), update `player.Position`, `player.Rotation`, and `cam.Position`/`cam.Rotation` inside `scene.OnUpdate:Connect(on_update)`. The Studio runtime calls `sdk.sync()` automatically after `update(dt)`.
5. **Never mix `then`/`do` with `:`** on the same block header.

---

## 16. Animation Clips (`animations/*.anim.json`)

The Studio animation editor stores clips as JSON in `animations/`. A clip owns one
track per animated instance; containers (folders, models, services) are never
tracks, they can only *own* a clip that plays on their parts.

```json
{
  "name": "wave",
  "loop": true,
  "length": 2.5,
  "tracks": [
    {
      "node": "n14",
      "name": "Torso",
      "keys": [
        {"t":0.0,"px":0,"py":2,"pz":0,"rx":0,"ry":0,"rz":0,"sx":2,"sy":2,"sz":2},
        {"t":1.0,"px":0,"py":3,"pz":0,"rx":0,"ry":45,"rz":0,"sx":2,"sy":2,"sz":2}
      ]
    }
  ]
}
```

- `node` is the scene id (preferred lookup); `name` is the fallback used when a
  project is re-imported.
- Keys hold position (`p*`), rotation in degrees (`r*`) and size (`s*`); values
  are linearly interpolated between keys, `t` is seconds from clip start.
- Legacy single-track clips (`{"name","loop","keyframes":[...]}`) still load and
  animate the instance that owns the clip.
- Playback: an instance with `animPath` + `animAutoPlay: true` in `scene.json`
  plays its clip every frame (editor, Play mode and exported games); the clip's
  tracks drive the parts they name, exactly like a Roblox `AnimationTrack`.

### 16.1 Time, FPS and auto-keying

`fps` (1..240, default 30) is stored in the clip and governs authoring:

```json
{"name":"wave","loop":true,"fps":60,"length":2.5,"tracks":[]}
```

- All scrub positions and captured keys snap to the frame grid `1/fps`, so
  scrubbing to 1.14 s writes a key exactly at 1.14 s.
- **Len** sets the clip duration (`length`); keys past it extend the clip.
- **AutoKey** (on by default): with the animator open, moving / rotating / scaling
  a part records a key for that part at the playhead. The first edit of a part
  that has no track yet also snapshots its untouched pose at `t = 0`, so scrubbing
  back to 0 shows the original placement while the playhead frame holds the new one.
- The timeline bar is a continuous scrub surface (drag anywhere on it); the header
  shows `t=…s f<frame>/<total> @ <fps>fps`.

Studio workflow: select a part → ribbon **Anim** → **+ Part** (adds the track) →
scrub the timeline → move/rotate/scale with the gizmo (auto-key) → **Play**.
**Save** writes the file and attaches it to the owning part or model.

## 17. Sky Panorama

The `Environment` node accepts an equirectangular panorama (`2:1`, e.g. 4096×2048):

```json
{"name":"Environment","className":"Environment","clockTime":14,
 "skyPreset":"Day","skyTexture":"assets/sky_dusk.jpg","skyTextureRotation":0.0}
```

- Ribbon **Sky** → **Sky Image** picks an image (it is copied into the project's
  `assets/`); **Clear** returns to the gradient sky driven by `skyTopColor` /
  `skyBotColor` / `clockTime`; **-15 / +15** rotate the panorama.
- The renderer samples the panorama by view direction (true equirectangular
  mapping, repeat along U), so it pans correctly while orbiting the camera, and it
  is drawn in the editor, in Play mode and in exported games.
- Without a panorama the six-vertex top/horizon gradient is used, exactly as before.

## 18. Exporting an APK (Build APK sheet)

The **Build APK** ribbon button opens the export sheet. Everything is configured
per project and applied while the APK is assembled on the device:

| Field | Effect |
| --- | --- |
| Application | launcher label (`android:label`) |
| Package id | `package=` of the exported APK |
| Version name | `android:versionName` (any string) |
| Version code | `android:versionCode` (integer, used for updates) |
| App icon | the chosen image replaces every `res/mipmap*/ic_launcher.png` in the base APK (centre-cropped square, 512×512) |
| Signing key | empty alias = the studio release identity; a name creates a password-protected `PKCS12` keystore under `filesDir/signing/<alias>.p12`, reused on every later build so updates install over the previous APK |
| Key password | unlocks/creates that keystore (min. 4 characters) |

The built APK is saved to `Downloads` (or shared through the system sheet); the
studio does not install packages itself and declares no permissions.

## 19. AI Assistant (OpenRouter)

Ribbon **AI** opens the assistant. It edits the open project for you.

### Three model roles

| Role | Default | What it does |
|------|---------|--------------|
| **Plan** | `deepseek/deepseek-r1:free` | receives the project snapshot and writes a short numbered plan (no code) |
| **Code** | `nvidia/nemotron-3.5-super-vl:free` | turns the plan into the JSON action list that is executed |
| **Art** | `google/gemini-2.0-flash-exp:free` | draws images (textures, panoramas) requested by `op:"image"` |

Tap a role chip to pick another model. The picker is a short curated list (8 entries),
`Other id...` for any OpenRouter id, and `Fetch all` to pull the live catalogue. Every role
can be set independently and is remembered for the session.

`Plan first: ON` runs the planner before the coder; when the planner fails the coder runs anyway.
If the coder returns text that is not the expected JSON, the request is sent back to the coder
once, with the parse error attached.

### What is sent with every request

1. **The engine brief** (`StudioApp::aiEngineBrief()`, ~11 KB): what the engine literally is
   (Obsidronium JIT, Vulkan renderer, physics), the project layout, the coordinate system and
   units, every node class, every property with its range and meaning, what actually changes the
   look of a part (color/transparency/texture, not `material`), light and camera rules, the
   environment and panorama, the full script grammar and API, the animation clip format and the
   animator's fps snapping, the console, and the action protocol with worked examples.
2. **The project snapshot**: the node tree with classes/positions/sizes/bindings, the clip list
   with track counts and fps, and the source of `main.obs` plus up to two game scripts (truncated).
3. **The plan** (when enabled) and **your request**.

Style rules in the brief forbid typographic punctuation: only ASCII, a plain hyphen `-` instead
of em dashes, straight quotes, `...` instead of `…`. As a second line of defence every written
file, name and label passes through `StudioApp::asciiOnly()` before it touches the project, so
smart quotes and long dashes can never end up in a `.lua`, `.obs` or `.json`.

### What the model can do

| op | effect |
|----|--------|
| `add` | new node of any class (Box, Wedge, Sphere, Cylinder, Plane, Part, GltfModel, Model, Folder, Camera3D, DirectionalLight3D, PointLight3D, StaticBody3D, RigidBody3D, CollisionBox, CollisionSphere, Area3D, Script, TextLabel, Frame) |
| `set` | any property: pos/size/rot/color/transparent/collidable/static/castShadow/segments/fov/energy/range, sky time of day and panorama, model and animation binding, label text |
| `delete` | remove a node by name or id |
| `script` | write a complete `scripts/*.lua`, `*.obs` or `main.obs` |
| `anim` | write `animations/*.anim.json` with arbitrary key times (snapped to 1/fps), fps and loop |
| `image` | draw an image with the Art model and save it to `assets/`, then apply it as a sky panorama or as a part texture |
| `cmd` | run one Obsidronium statement in the console |

Applied actions are printed in Output, `scene.json` is saved, new clips open in the animator and
new images are applied to their target. Failures (401 key, 402 credits, 429 rate limit, invalid
JSON) are reported in the sheet.

## 20. Graphics and shaders

Settings -> **Graphics / Shaders...**:

- **Preset**: Performance / Balanced / Quality (cyclic). Balanced is the default.
- **Shadows**: `Off` / `Fast` (one tap, harder edge) / `Soft 3x3` (3x3 PCF). Setting a custom
  value switches the preset label to `Custom`.
- **Shadow %**: strength of the shadow term blended over the lit color (40 / 70 / 100).
- **Mesh**: tessellation multiplier applied to every primitive at frame build time
  (Low = 0.5x, Normal = 1x, High = 1.5x, clamped to 6..96 segments). Per-part `Segments` in the
  inspector still wins on top of it.
- **Sky**: panorama grid density 12x6 / 32x16 / 48x24.
- **Draw dist**: parts farther than 30/45/60/90 units from the camera are skipped (Off = all).
- **Grid**: editor grid / wireframes; it is always off in the exported game unless enabled.

Renderer side: the shadow pass is skipped entirely when shadows are `Off`, the shadow map texel
size is a push constant (no hardcoded `1/1024`), soft shadows use 9 taps and fast uses 1 tap, and
the strength blends the shadow over the lit color. Settings are stored in `<projects>/graphics.json`
and are read by both the studio and the exported game at start.

## 21. Saving, importing and crash protection

### Game archive

Projects tab (Home, where the project cards are):

- **Save game** packs the open project into `Downloads/ObsidianGames/<name>.obsgame`
  (a plain zip: `main.obs`, `scene.json`, `scripts/`, `animations/`, `assets/`). Runtime junk
  (`_ai_backup`, `.play_lock`, `crash.log`) is skipped.
- **Import game** opens the system picker, accepts `.obsgame` / `.zip`, unpacks it into the
  projects folder under a free name (`Name`, `Name_2`, ...), strips a single wrapper folder if
  the archive has one, rejects entries containing `..`, and refuses an archive without
  `main.obs`/`main.lua` (the half-unpacked folder is removed). The project list refreshes
  immediately and the game opens like any other project.

### Why Play can no longer take the app down with it

1. **Parser gate.** Every `.obs`/`.lua` file in the project (including `main.obs`) is checked
   with the engine's own front end, `obsidian_check()`, before the runtime is opened. A syntax
   error cancels Play and prints `file: line:col: message` instead of feeding broken code to
   the JIT. AI-written scripts go through the same gate *before* they are saved, and the error
   is sent back to the model for one automatic repair round.
2. **`main.obs` is protected.** The AI can never overwrite the entry script. Its code is saved
   as `scripts/ai_main_N.lua` and a single `require('scripts.ai_main_N')` line is merged into
   `main.obs` - and that merge is itself parser-checked.
3. **Backups.** Before the AI replaces any file, the old content is copied to
   `<project>/_ai_backup/<same path>`. **Undo AI** in the AI sheet copies them back and reloads
   the scene.
4. **Crash marker.** Play writes `<project>/.play_lock`; a clean stop removes it. If the studio
   starts and finds it, the previous session died during Play: the AI backups are restored
   automatically and the log below is shown.
5. **Crash log.** `SIGSEGV/SIGBUS/SIGABRT/SIGFPE/SIGILL` are caught by a handler in
   `native.cpp` that appends `<signal> phase=<breadcrumb>` (and the fault address) to
   `<projects>/crash.log` and exits cleanly. On the next launch the studio prints that line in
   Output. Breadcrumbs are `play`, `play_frame`, `ai_apply`, `ai_image`, `export`,
   `open_project`.

The AI brief also gained hard rules: no `while true`, no unbounded recursion, per-frame work
only inside connected functions, nil checks before use, scripts under 120 lines, and never
rewriting `main.obs`.
