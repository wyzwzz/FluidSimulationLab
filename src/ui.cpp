#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace {
constexpr ImVec4 mint{.34f, .91f, .79f, 1}, dim{.53f, .62f, .70f, 1};
constexpr ImU32 accent = IM_COL32(88, 232, 201, 255);
const char* modes[] = {"彩色烟雾", "速度方向", "压力", "投影前散度", "投影后散度", "涡量", "温度"};
const char* views[] = {"体积烟雾", "密度积分", "光源透射率", "温度", "三维速度"};
const char* fireViews[] = {"火焰与烟雾", "燃料浓度", "温度场", "燃烧速率", "烟尘密度", "自发光"};
const char* waterViews[] = {"水面与反射", "粒子深度", "水层厚度", "表面法线", "泡沫", "原始等深线"};
const char* waterPresets[] = {"溃坝", "双向对撞", "水槽落块"};
const char* waterLabels[] = {"初始粒子", "清空网格", "粒子到网格", "速度与外力", "计算散度",
                             "压力迭代", "压力投影", "网格到粒子", "清空屏幕",   "深度与厚度",
                             "横向平滑", "纵向平滑", "水面着色",   "绘制与界面"};
const char* phaseViews[] = {"水火耦合", "蒸汽浓度", "气相温度", "燃烧速率", "蒸发速率", "动量交换"};
const char* phasePresets[] = {"溃坝灭火", "落水扑火", "热喷流"};
const char* phaseLabels[] = {"清空网格",   "粒子到网格", "速度与外力", "两相交换",  "水压投影",
                             "网格到粒子", "气相散度",   "气压迭代",   "气压投影",  "水面深度",
                             "深度平滑",   "水面着色",   "体积合成",   "绘制与界面"};
const char* scenarios[] = {"篝火", "喷火器", "蜡烛"};
const char* labels[] = {"速度平流", "涡量计算", "浮力与外力", "计算散度", "压力迭代", "压力投影", "物质输运",
                        "平流校正", "燃烧反应", "体积光照",   "场可视化", "辉光提取", "色调映射", "绘制与界面"};
void heading(const char* title) {
    ImGui::Spacing();
    ImGui::TextColored(mint, "%s", title);
    ImGui::Separator();
}
void slider(const char* name, float& value, float lo, float hi) {
    ImGui::PushID(name);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    ImGui::SameLine(85);
    ImGui::SetNextItemWidth(155);
    ImGui::SliderFloat("##s", &value, lo, hi, "", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine(248);
    ImGui::Text("%.3f", value);
    ImGui::PopID();
}
} // namespace

void initStyle() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const char* font = "C:/Windows/Fonts/msyh.ttc";
    if (!fs::exists(font))
        throw std::runtime_error("Microsoft YaHei required");
    io.Fonts->AddFontFromFileTTF(font, 17, nullptr, io.Fonts->GetGlyphRangesChineseFull());
    io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeuib.ttf", 26);
    auto& s = ImGui::GetStyle();
    s.WindowPadding = {21, 18};
    s.ItemSpacing = {8, 6};
    s.FramePadding = {8, 4};
    s.WindowBorderSize = 0;
    s.FrameRounding = 5;
    s.GrabRounding = 4;
    s.ScrollbarSize = 9;
    auto c = s.Colors;
    c[ImGuiCol_WindowBg] = {.061f, .083f, .115f, 1};
    c[ImGuiCol_Text] = {.87f, .91f, .96f, 1};
    c[ImGuiCol_Separator] = {.15f, .20f, .26f, 1};
    c[ImGuiCol_Button] = c[ImGuiCol_FrameBg] = {.113f, .15f, .198f, 1};
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_FrameBgHovered] = {.17f, .25f, .31f, 1};
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_FrameBgActive] = {.12f, .32f, .33f, 1};
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_CheckMark] = mint;
    c[ImGuiCol_SliderGrabActive] = {.8f, 1, .94f, 1};
}
void Controls::input(Vec uv, bool left, bool right, bool pressed, bool inside) {
    p.stroke = 0;
    p.wall = {};
    p.delta = {};
    p.mouse = uv;
    if (pressed && inside) {
        offset = {p.center.x - uv.x, p.center.y - uv.y};
        dragging = left && p.obstacle && std::hypot(offset.x, offset.y) < p.radius;
        stirring = !dragging;
        last = uv;
    }
    if (!left && !right)
        dragging = stirring = false;
    if (dragging && left) {
        auto axis = [&](float pos, float& center, float& speed) {
            float dest = std::clamp(pos, p.radius + .003f, .997f - p.radius);
            speed = std::clamp((dest - center) / p.dt, -1.25f, 1.25f);
            center += speed * p.dt;
        };
        axis(uv.x + offset.x, p.center.x, p.wall.x);
        axis(uv.y + offset.y, p.center.y, p.wall.y);
    } else if (stirring && inside) {
        p.delta = {uv.x - last.x, uv.y - last.y};
        p.stroke = left ? 1 : 2;
        if (automaticColor)
            ImGui::ColorConvertHSVtoRGB(std::fmod(.53f + .16f * p.time, 1.f), .94f, 1, p.color[0], p.color[1],
                                        p.color[2]);
    }
    last = uv;
}

void Controls::volumeInput(Vec uv, bool inside) {
    auto& io = ImGui::GetIO();
    if (ImGui::IsMouseClicked(0))
        dragging = inside;
    if (ImGui::IsMouseClicked(1))
        stirring = inside;
    dragging &= io.MouseDown[0];
    stirring &= io.MouseDown[1];
    if (dragging) {
        p.yaw -= io.MouseDelta.x * 5.f / side;
        p.pitch = std::clamp(p.pitch + io.MouseDelta.y * 4.f / side, .015f, 1.48f);
        orbit = false;
    }
    if (orbit)
        p.yaw += p.dt * .38f;
    if (inside)
        p.distance = std::clamp(p.distance * std::exp(-io.MouseWheel * .095f), 1.05f, 3.5f);
    p.stroke = inside && stirring;
    p.delta = {io.MouseDelta.x / side, io.MouseDelta.y / side};
    p.mouse = uv;
    if (inside && (dragging || stirring))
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
}

void Controls::setPreset(int preset) {
    fire = true;
    burn = Combustion{};
    burn.preset = preset;
    p = Params{};
    p.obstacle = 0;
    p.pitch = .175f;
    p.yaw = .36f;
    p.distance = 1.64f;
    p.lift = 1.10f;
    p.decay = .84f;
    p.swirl = 18.f;
    p.jet = .57f;
    p.extinction = 32.f;
    p.brush = .047f;
    p.exposure = 1.f;
    if (preset == 1) {
        p.jet = 1.10f;
        p.lift = .54f;
        p.swirl = 12.f;
        p.yaw = -.15f;
        burn.rate = 4.8f;
        burn.soot = .073f;
    } else if (preset == 2) {
        p.jet = .24f;
        p.lift = .51f;
        p.swirl = 2.2f;
        p.distance = 1.53f;
        p.pitch = .08f;
        burn.rate = 6.9f;
        burn.cooling = 3.5f;
        burn.soot = .018f;
        burn.bloom = .18f;
    }
    reset = true;
}
void Controls::setWater(int preset) {
    water = true;

    liquid.preset = preset;
    p.yaw = .53f;
    p.pitch = .46f;
    p.distance = 2.02f;
    p.brush = .105f;
    p.mode = 0;
    reset = true;
}
void Controls::waterPanel() {
    heading("液体实验");
    for (int i = 0; i < 3; i++) {
        if (i)
            ImGui::SameLine();
        bool selected = liquid.preset == i;
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.07f, .32f, .49f, 1));
        if (ImGui::Button(waterPresets[i], {90, 29}))
            setWater(i);
        if (selected)
            ImGui::PopStyleColor();
    }
    ImGui::TextColored(dim, "1,048,576 粒子    /    96 x 80 x 64");
    slider("重力", liquid.gravity, 0, 170);
    slider("FLIP 比例", liquid.flip, 0, 1);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("压力迭代");
    ImGui::SameLine(85);
    ImGui::SetNextItemWidth(155);
    if (ImGui::SliderInt("##pressure", &iterations, 12, 120, "", ImGuiSliderFlags_AlwaysClamp))
        iterations &= ~1;
    ImGui::SameLine(248);
    ImGui::Text("%d", iterations);
    slider("搅动半径", p.brush, .035f, .22f);
    heading("水面与光照");
    slider("深度平滑", liquid.smoothing, 0, 9);
    slider("吸收强度", liquid.absorption, 0, 2);
    slider("折射强度", liquid.refraction, 0, 1);
    slider("泡沫强度", liquid.foam, 0, 1);
    ImGui::Checkbox("自动环绕", &orbit);
}
void Controls::setPhases(int preset) {
    setWater(preset);
    coupled = true;
    iterations = 72;
    phase.hold = preset != 2;
    p.yaw = .32f;
    p.pitch = .29f;
    p.distance = 1.91f;
}
void Controls::phasePanel() {
    heading("水、火与蒸汽");
    for (int i = 0; i < 3; i++) {
        if (i)
            ImGui::SameLine();
        bool selected = liquid.preset == i;
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.09f, .36f, .40f, 1));
        if (ImGui::Button(phasePresets[i], {90, 29}))
            setPhases(i);
        if (selected)
            ImGui::PopStyleColor();
    }
    ImGui::Checkbox("双向耦合  C", &phase.enabled);
    ImGui::SameLine(166);
    ImGui::Checkbox("热源  F", &phase.feed);
    if (liquid.preset != 2) {
        ImGui::Checkbox("自动放水", &phase.automatic);
        ImGui::SameLine(166);
        ImGui::BeginDisabled(!phase.hold);
        if (ImGui::Button(phase.hold ? "放水  G" : "已放水", {110, 26}))
            phase.hold = false;
        ImGui::EndDisabled();
    }
    slider("热源功率", phase.power, 0, 2);
    slider("动量交换", phase.drag, 0, 40);
    slider("蒸发系数", phase.evaporation, 0, 2);
    heading("水面与体积");
    slider("蒸汽消光", phase.steam, 0, 2);
    slider("水体吸收", liquid.absorption, 0, 2);
    slider("搅动半径", p.brush, .035f, .22f);
    ImGui::Checkbox("自动环绕", &orbit);
}
Params Controls::push() const {
    Params data = p;
    if (water) {
        data.center = {liquid.gravity, liquid.flip};
        data.wall = {liquid.foam, liquid.absorption};
        data.radius = liquid.smoothing;
        data.lift = liquid.refraction;
        data.emit = liquid.preset;
        if (coupled) {
            data.swirl = phase.drag;
            data.decay = phase.evaporation;
            data.wind = phase.feed ? phase.power : 0.f;
            data.color[0] = phase.steam;
            data.obstacle = (phase.enabled ? 1 : 0) | (phase.hold ? 2 : 0);
        }
    } else if (fire) {
        // The fire pipeline uses the 2D obstacle and color slots for reaction parameters.
        data.center = {burn.rate, burn.ignition};
        data.wall = {burn.heat, burn.soot};
        data.color[0] = burn.supply;
        data.color[1] = burn.cooling;
        data.color[2] = burn.bloom;
        data.emit = (burn.preset << 2) | (burn.pilot ? 2 : 0) | p.emit;
    }
    return data;
}
void Controls::firePanel() {
    heading("燃烧实验");
    for (int j = 0; j < 3; j++) {
        if (j)
            ImGui::SameLine();
        bool selected = burn.preset == j;
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.63f, .245f, .076f, 1));
        if (ImGui::Button(scenarios[j], {90, 29}) && !selected)
            setPreset(j);
        if (selected)
            ImGui::PopStyleColor();
    }
    bool feed = p.emit != 0;
    if (ImGui::Checkbox("供给燃料  F", &feed))
        p.emit = feed;
    ImGui::SameLine(150);
    ImGui::Checkbox("引火  I", &burn.pilot);
    slider("燃料浓度", burn.supply, .1f, 2);
    slider("点火阈值", burn.ignition, .1f, 1);
    slider("反应速率", burn.rate, .2f, 10);
    slider("放热系数", burn.heat, .1f, 4);
    slider("冷却速率", burn.cooling, .4f, 6);
    slider("产烟系数", burn.soot, 0, .4f);
    heading("体积与光照");
    slider("辉光", burn.bloom, 0, 1);
    slider("曝光", p.exposure, .1f, 2.5f);
    slider("烟尘消光", p.extinction, 0, 80);
    ImGui::Checkbox("自动环绕", &orbit);
    if (ImGui::CollapsingHeader("流场与交互")) {
        slider("浮力", p.lift, 0, 2);
        slider("涡量增强", p.swirl, 0, 30);
        slider("水平风", p.wind, -.55f, .55f);
        slider("喷射速度", p.jet, 0, 1.5f);
        slider("画笔半径", p.brush, .008f, .12f);
        slider("烟雾耗散", p.decay, 0, 2);
    }
}

void Controls::draw(const Gpu& gpu, VkDescriptorSet texture) {
    auto& io = ImGui::GetIO();
    auto size = io.DisplaySize;
    constexpr float panel = 340;
    side = std::min(size.x - panel, size.y);
    origin = {(size.x - panel - side) * .5f, (size.y - side) * .5f};
    auto canvas = ImGui::GetBackgroundDrawList();
    ImVec2 end = {origin.x + side, origin.y + side};
    canvas->AddImage((ImTextureID)texture, origin, end);
    canvas->AddRect(origin, end, IM_COL32(31, 45, 61, 255));
    const auto viewNames = coupled  ? phaseViews
                           : water  ? waterViews
                           : fire   ? fireViews
                           : volume ? views
                                    : modes;
    int viewCount = coupled  ? IM_ARRAYSIZE(phaseViews)
                    : water  ? IM_ARRAYSIZE(waterViews)
                    : fire   ? IM_ARRAYSIZE(fireViews)
                    : volume ? IM_ARRAYSIZE(views)
                             : IM_ARRAYSIZE(modes);
    switchMode = switchFire = switchWater = switchPhases = false;
    if (!io.WantTextInput && !ImGui::IsAnyItemActive()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false))
            paused = !paused;
        if (ImGui::IsKeyPressed(ImGuiKey_N))
            single = true;
        if (ImGui::IsKeyPressed(ImGuiKey_R, false))
            reset = true;
        switchPhases = ImGui::IsKeyPressed(ImGuiKey_F5, false);
        if (coupled) {
            if (ImGui::IsKeyPressed(ImGuiKey_C, false))
                phase.enabled = !phase.enabled;
            if (ImGui::IsKeyPressed(ImGuiKey_F, false))
                phase.feed = !phase.feed;
            if (ImGui::IsKeyPressed(ImGuiKey_G, false))
                phase.hold = false;
        }
        switchMode = ImGui::IsKeyPressed(ImGuiKey_F2, false);
        switchWater = ImGui::IsKeyPressed(ImGuiKey_F4, false);
        switchFire = ImGui::IsKeyPressed(ImGuiKey_F3, false);
        if (fire) {
            if (ImGui::IsKeyPressed(ImGuiKey_F, false))
                p.emit = 1 - p.emit;
            if (ImGui::IsKeyPressed(ImGuiKey_I, false))
                burn.pilot = !burn.pilot;
        }
        for (int i = 0; i < viewCount; i++)
            if (ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + i), false))
                p.mode = i;
    }
    ImGui::SetNextWindowPos({size.x - panel, 0});
    ImGui::SetNextWindowSize({panel, size.y});
    if (volume) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 4));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(7, 3));
    }
    if (fire) {
        ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(1, .62f, .27f, 1));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(1, .62f, .27f, 1));
    }
    ImGui::Begin("Fluid Lab", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    auto dl = ImGui::GetWindowDrawList();
    auto top = ImGui::GetCursorScreenPos();
    for (int j = 0; j < 3; j++)
        dl->AddBezierCubic({top.x, top.y + 11 + 7 * j}, {top.x + 12, top.y - 1 + 7 * j},
                           {top.x + 18, top.y + 19 + 7 * j}, {top.x + 31, top.y + 6 + 7 * j}, accent, 2.6f);
    ImGui::Indent(42);
    ImGui::PushFont(io.Fonts->Fonts[1]);
    ImGui::TextUnformatted("Fluid Lab");
    ImGui::PopFont();
    ImGui::Unindent(42);
    ImGui::SameLine(158);
    if (ImGui::Button(volume ? "2D" : "3D", {40, 30}))
        switchMode = true;
    ImGui::SameLine();
    if (ImGui::Button(fire ? "烟雾" : "火焰", {49, 30}))
        switchFire = true;
    ImGui::SameLine();
    if (ImGui::Button(water && !coupled ? "烟雾" : "水体", {49, 30}))
        switchWater = true;
    if (ImGui::Button(coupled ? "三维烟雾  F5" : "多相耦合  F5", {126, 26}))
        switchPhases = true;
    ImGui::SameLine();
    ImGui::TextColored(dim, coupled  ? "FLIP  /  GAS  /  3D"
                            : water  ? "FLIP  /  WATER"
                            : fire   ? "FIRE  /  128³"
                            : volume ? "3D MAC  /  128³"
                                     : "2D MAC  /  1024²");
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.095f, .33f, .31f, 1));
    if (ImGui::Button(paused ? "继续" : "暂停", {91, 32}))
        paused = !paused;
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("单步", {90, 32}))
        single = true;
    ImGui::SameLine();
    if (ImGui::Button("重置", {90, 32}))
        reset = true;
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##mode", &p.mode, viewNames, viewCount);
    if (coupled)
        phasePanel();
    else if (water)
        waterPanel();
    else if (fire)
        firePanel();
    else {
        if (volume) {
            heading("体积渲染");
            bool shadows = p.shadow > 0;
            if (ImGui::Checkbox("自阴影", &shadows))
                p.shadow = shadows ? 1.f : 0.f;
            ImGui::SameLine(150);
            ImGui::Checkbox("自动环绕", &orbit);
            slider("消光系数", p.extinction, 1, 80);
            slider("反照率", p.albedo, 0, 1);
            slider("光源方位", p.lightAngle, -3.142f, 3.142f);
            slider("曝光", p.exposure, .15f, 3);
        }
        heading("流场参数");
        slider("浮力", p.lift, 0, 1.5f);
        slider("涡量增强", p.swirl, 0, 48);
        slider("水平风", p.wind, -.55f, .55f);
        slider("烟雾耗散", p.decay, 0, 2);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("压力迭代");
        ImGui::SameLine(85);
        ImGui::SetNextItemWidth(155);
        if (ImGui::SliderInt("##pressure", &iterations, 8, 120, "", ImGuiSliderFlags_AlwaysClamp))
            iterations &= ~1;
        ImGui::SameLine(248);
        ImGui::Text("%d", iterations);
        heading("交互与发射器");
        bool jets = p.emit != 0, block = p.obstacle != 0;
        if (ImGui::Checkbox("持续喷射", &jets))
            p.emit = jets;
        ImGui::SameLine(150);
        if (ImGui::Checkbox(volume ? "球形障碍物" : "圆形障碍物", &block))
            p.obstacle = block;
        slider("喷射速度", p.jet, 0, 1.1f);
        if (block)
            slider("障碍半径", p.radius, .025f, .2f);
        p.center.x = std::clamp(p.center.x, p.radius + .003f, .997f - p.radius);
        p.center.y = std::clamp(p.center.y, p.radius + .003f, .997f - p.radius);
        slider("画笔半径", p.brush, .008f, .12f);
        if (!volume) {
            ImGui::Checkbox("自动换色", &automaticColor);
            ImGui::SameLine(150);
            ImGui::TextUnformatted("笔刷颜色");
            ImGui::SameLine();
            if (ImGui::ColorEdit3("##ink", p.color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel))
                automaticColor = false;
        }
    }
    for (int i = 0; i < Stages; i++)
        smooth[i] += .08 * (gpu.ms[i] - smooth[i]);
    renderMs += .08 * (gpu.drawMs - renderMs);
    double total = std::accumulate(smooth.begin(), smooth.end(), renderMs);
    ImGui::Spacing();
    ImGui::TextColored(mint, "GPU 计时");
    ImGui::SameLine(125);
    ImGui::Text("%.2f ms   /   %.0f FPS", total, io.Framerate);
    ImGui::Separator();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, volume ? 1.f : 3.f));
    for (int i = 0; i <= Stages; i++) {
        if ((water && !coupled && i == Seed) || (!volume && i == Lighting) ||
            (!water && !fire && (i == React || i == Bloom || i == Composite)))
            continue;
        double val = i == Stages ? renderMs : smooth[i];
        auto pos = ImGui::GetCursorScreenPos();
        float y = pos.y + 7;
        dl->AddRectFilled({pos.x + 94, y}, {pos.x + 207, y + 5}, IM_COL32(38, 53, 68, 255), 2);
        float length = float(113 * val / std::max(.0001, total));
        dl->AddRectFilled({pos.x + 94, y}, {pos.x + 94 + length, y + 5}, accent, 2);
        ImGui::TextColored(dim, "%s",
                           coupled                  ? phaseLabels[i]
                           : water                  ? waterLabels[i]
                           : volume && i == Display ? "光线步进"
                                                    : labels[i]);
        ImGui::SameLine(244);
        ImGui::Text("%.3f", val);
    }
    ImGui::PopStyleVar();
    ImGui::Spacing();
    ImGui::TextColored(dim, "%s", gpu.props.deviceName);
    ImGui::End();
    if (fire)
        ImGui::PopStyleColor(2);
    if (volume)
        ImGui::PopStyleVar(2);
    {
        Vec uv = {(io.MousePos.x - origin.x) / side, (io.MousePos.y - origin.y) / side};
        bool inside = !io.WantCaptureMouse && uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1;
        if (volume)
            volumeInput(uv, inside);
        else
            input(uv, io.MouseDown[0], io.MouseDown[1], ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1),
                  inside);
        if (inside) {
            bool over = !volume && p.obstacle && std::hypot(uv.x - p.center.x, uv.y - p.center.y) < p.radius;
            if (over || dragging)
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            else if (!volume || stirring)
                canvas->AddCircle(io.MousePos, side * p.brush / (volume ? p.distance * .736f : 1.f),
                                  IM_COL32(200, 230, 255, 160));
        }
    }
    auto tag = [&](float x, float y, const char* text, ImU32 col) {
        auto extent = ImGui::CalcTextSize(text);
        canvas->AddRectFilled({x - 10, y - 6}, {x + extent.x + 10, y + extent.y + 6}, IM_COL32(12, 20, 29, 207),
                              6);
        canvas->AddText({x, y}, col, text);
    };
    tag(origin.x + 24, origin.y + 22, viewNames[p.mode], fire ? IM_COL32(255, 174, 94, 255) : accent);
    if (water)
        tag(origin.x + 24, origin.y + 60, (coupled ? phasePresets : waterPresets)[liquid.preset],
            IM_COL32(160, 211, 255, 255));
    if (fire)
        tag(origin.x + 24, origin.y + 60, scenarios[burn.preset], IM_COL32(236, 228, 215, 255));
    char clock[64];
    snprintf(clock, sizeof clock, "%s   /   %07.2f s", paused ? "PAUSED" : "LIVE", p.time);
    tag(end.x - 24 - ImGui::CalcTextSize(clock).x, origin.y + 22, clock, accent);
    tag(origin.x + 24, end.y - 39,
        coupled  ? "左键旋转    右键搅动    C 耦合开关    1-6 切换视图"
        : water  ? "左键旋转    滚轮缩放    右键搅动    1-6 切换视图"
        : fire   ? "左键旋转    滚轮缩放    右键添火    F3 切至烟雾"
        : volume ? "左键旋转    滚轮缩放    右键注烟    F2 切至 2D"
                 : "左键绘制    右键搅动    拖动圆盘    1-7 切换视图",
        IM_COL32(199, 216, 232, 255));
}
