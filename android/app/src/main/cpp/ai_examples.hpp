#pragma once
// Example code handed to the AI models. Kept in one place so a CI host test
// (android/tests/test_ai_examples.cpp) can prove the example really compiles with the
// engine's own parser - a model that copies it can never be led into invalid syntax.
namespace AiExamples {

inline const char *kScript = R"OBS(-- scripts/example.lua - complete, working script in the engine dialect
json = require('json')
sdk = require('scripts.obsidian_sdk')
scene = sdk.Scene()
world = scene:GetNode('World3D')
sdk.load_scene('scene.json', world)

elapsed = 0.0

func spin(float dt):
    elapsed += dt
    cube = world:FindFirstChild('Cube')
    if cube:
        cube.Rotation = Vector3.new(0, elapsed * 45.0, 0)
        cube.Color = Color3.fromRGB(60, 160, 255)
    scene:step(dt)

func on_touch(int id, float x, float y, bool down):
    if down:
        print('tap ' .. tostring(id))

scene.OnUpdate:Connect(spin)
)OBS";

inline const char *kActions = R"JSON({"say":"Wall added and animated.","actions":[
 {"op":"add","parent":"World3D","name":"Wall","class":"Box","pos":[0,3,0],"size":[12,6,1],
  "color":"#8A8F98","collidable":true,"static":true},
 {"op":"anim","path":"animations/wall.anim.json","fps":30,"length":2.0,"loop":true,
  "tracks":[{"node":"Wall","name":"Wall","keys":[
   {"t":0,"px":0,"py":3,"pz":0,"rx":0,"ry":0,"rz":0,"sx":12,"sy":6,"sz":1},
   {"t":1,"px":0,"py":5,"pz":0,"rx":0,"ry":90,"rz":0,"sx":12,"sy":6,"sz":1}]}]},
 {"op":"script","path":"scripts/rotate.lua","content":"print('hello')\n"}
]})JSON";

} // namespace AiExamples
