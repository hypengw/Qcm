local spirv = require("@lito.spirv")
local target = lito.target({ kind = "bin", name = "qcm-ui-vui" })
local compiler = lito.tool("glslang")
local inputs = {}
local content = {
  "module qcm.vui_ui:images.backdrop_spirv;",
  "import vui.render.spirv;",
  "namespace qcm::vui_ui::backdrop_spirv {",
}

for _, name in ipairs({ "playbar_mix", "cover_downsample", "cover_freeze" }) do
  local shader = spirv.compile({
    backend = "glslang", tool = compiler, language = "glsl", stage = "fragment",
    target_env = "vulkan1.1", source = "shaders/" .. name .. ".frag",
    include_directories = { "shaders" }, output = "shaders/" .. name .. ".spv",
  })
  inputs[#inputs + 1] = shader.spirv
  content[#content + 1] = "inline constexpr auto " .. name .. " = vui::gpu::shaders::decode({"
  content[#content + 1] = '#embed "@INPUT:' .. #inputs .. '@"'
  content[#content + 1] = "});"
end
content[#content + 1] = "}"
lito.target_add_generated_source(target, lito.write({
  output = "src/images/backdrop_spirv.cppm", inputs = inputs,
  content = table.concat(content, "\n") .. "\n",
}).output)

local arb = lito.host_tool(target, "vui-tools", "vui-arb")
for _, name in ipairs({ "settings", "album", "browse", "playback", "provider", "window" }) do
  local generated = lito.run({
    tool = arb,
    cwd = ".",
    inputs = { "l10n/" .. name .. "_en.arb", "l10n/" .. name .. "_zh_Hans.arb" },
    outputs = { "src/l10n/" .. name .. ".cppm" },
    args = { "qcm.vui_ui:l10n." .. name, "qcm::vui_ui::l10n::" .. name,
             "@OUTPUT@", "@INPUT:1@", "@INPUT:2@" },
  })
  lito.target_add_generated_source(target, generated.outputs[1])
end
