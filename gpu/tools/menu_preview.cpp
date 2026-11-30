// SPDX-License-Identifier: GPL-2.0-or-later
// lbppc (M-R13, settings overlay design step 7): menu-preview draws the LBPPC look (bbport_menu_skin.cpp) off screen,
// without the game, a window or a GPU: a sample of each widget and one full page built from the row table
// (bbport_menu_rows.cpp) with made-up values, on a plain grey background, at 1280x720, 1920x1080 and 3840x2160. ImGui's
// draw lists are rasterized here on the CPU (triangles, the font atlas sampled bilinearly) and written as PNGs (miniz).
// The pictures hold only our own menu, so a person (or the worker) may look at them to judge spacing and legibility.
// It also checks the layout's numbers and exits non-zero when one fails: the smallest text 15 px or more at 720p, the
// sheet inside the window at all three sizes, every row's description within the strip's three lines and its status
// within one line at the narrowest sheet, every label within the label column.
//
//   ninja -C out/gpu menu-preview && out/gpu/menu-preview.exe <folder for the PNGs>   (no folder: checks only)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "miniz.h"

#include "bbport_menu_rows.h"
#include "bbport_menu_skin.h"
#include "lbp3_ui_style.h"

namespace {

// ---- textures (ImGui 1.92: the backend creates and updates them) and a CPU rasterizer ----
struct Texture {
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
};
std::vector<Texture> textures(1);

void UpdateTextures(ImDrawData* data) {
    if (!data->Textures) {
        return;
    }
    for (ImTextureData* tex : *data->Textures) {
        if (tex->Status == ImTextureStatus_OK || tex->Status == ImTextureStatus_Destroyed) {
            continue;
        }
        if (tex->Status == ImTextureStatus_WantDestroy) {
            tex->SetTexID(ImTextureID_Invalid);
            tex->BackendUserData = nullptr;
            tex->SetStatus(ImTextureStatus_Destroyed);
            continue;
        }
        if (tex->Status == ImTextureStatus_WantCreate) {
            textures.emplace_back();
            tex->SetTexID(ImTextureID(textures.size() - 1));
        }
        Texture& t = textures[size_t(tex->GetTexID())];
        t.w = tex->Width;
        t.h = tex->Height;
        t.rgba.assign(size_t(t.w) * t.h * 4, 0);
        const unsigned char* pixels = static_cast<const unsigned char*>(tex->GetPixels());
        for (int i = 0; i < t.w * t.h; ++i) {
            if (tex->Format == ImTextureFormat_Alpha8) {
                t.rgba[i * 4 + 0] = t.rgba[i * 4 + 1] = t.rgba[i * 4 + 2] = 255;
                t.rgba[i * 4 + 3] = pixels[i];
            } else {
                std::memcpy(&t.rgba[i * 4], pixels + i * 4, 4);
            }
        }
        tex->SetStatus(ImTextureStatus_OK);
    }
}

struct Canvas {
    int w, h;
    std::vector<float> rgb; // linear blend in 0..1 sRGB values (as the swapchain blends them)
};

void Sample(const Texture& t, float u, float v, float out[4]) {
    if (t.w == 0) {
        out[0] = out[1] = out[2] = out[3] = 1.0f;
        return;
    }
    const float x = u * t.w - 0.5f, y = v * t.h - 0.5f;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    float acc[4] = {};
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            const int px = std::clamp(x0 + dx, 0, t.w - 1), py = std::clamp(y0 + dy, 0, t.h - 1);
            const float wgt = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
            const unsigned char* p = &t.rgba[(size_t(py) * t.w + px) * 4];
            for (int c = 0; c < 4; ++c) {
                acc[c] += wgt * p[c] / 255.0f;
            }
        }
    }
    std::memcpy(out, acc, sizeof(acc));
}

void Rasterize(Canvas& canvas, ImDrawData* data) {
    for (const ImDrawList* list : data->CmdLists) {
        for (const ImDrawCmd& cmd : list->CmdBuffer) {
            if (cmd.UserCallback) {
                continue;
            }
            const Texture& tex = textures[std::min<size_t>(size_t(cmd.GetTexID()), textures.size() - 1)];
            const int cx0 = std::max(0, int(cmd.ClipRect.x)), cy0 = std::max(0, int(cmd.ClipRect.y));
            const int cx1 = std::min(canvas.w, int(std::ceil(cmd.ClipRect.z)));
            const int cy1 = std::min(canvas.h, int(std::ceil(cmd.ClipRect.w)));
            for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawVert* v[3];
                for (int k = 0; k < 3; ++k) {
                    v[k] = &list->VtxBuffer[int(cmd.VtxOffset + list->IdxBuffer[int(cmd.IdxOffset + i + k)])];
                }
                const float area = (v[1]->pos.x - v[0]->pos.x) * (v[2]->pos.y - v[0]->pos.y) -
                                   (v[2]->pos.x - v[0]->pos.x) * (v[1]->pos.y - v[0]->pos.y);
                if (std::fabs(area) < 1e-6f) {
                    continue;
                }
                const int x0 = std::max(cx0, int(std::floor(std::min({v[0]->pos.x, v[1]->pos.x, v[2]->pos.x}))));
                const int x1 = std::min(cx1, int(std::ceil(std::max({v[0]->pos.x, v[1]->pos.x, v[2]->pos.x}))));
                const int y0 = std::max(cy0, int(std::floor(std::min({v[0]->pos.y, v[1]->pos.y, v[2]->pos.y}))));
                const int y1 = std::min(cy1, int(std::ceil(std::max({v[0]->pos.y, v[1]->pos.y, v[2]->pos.y}))));
                for (int y = y0; y < y1; ++y) {
                    for (int x = x0; x < x1; ++x) {
                        const float px = x + 0.5f, py = y + 0.5f;
                        float b[3];
                        for (int k = 0; k < 3; ++k) {
                            const ImDrawVert* a = v[(k + 1) % 3];
                            const ImDrawVert* c = v[(k + 2) % 3];
                            b[k] = ((c->pos.x - a->pos.x) * (py - a->pos.y) - (px - a->pos.x) * (c->pos.y - a->pos.y)) /
                                   area;
                        }
                        if (b[0] < 0 || b[1] < 0 || b[2] < 0) {
                            continue;
                        }
                        float color[4] = {}, uv[2] = {};
                        for (int k = 0; k < 3; ++k) {
                            const ImU32 c = v[k]->col;
                            color[0] += b[k] * ((c >> IM_COL32_R_SHIFT) & 0xff) / 255.0f;
                            color[1] += b[k] * ((c >> IM_COL32_G_SHIFT) & 0xff) / 255.0f;
                            color[2] += b[k] * ((c >> IM_COL32_B_SHIFT) & 0xff) / 255.0f;
                            color[3] += b[k] * ((c >> IM_COL32_A_SHIFT) & 0xff) / 255.0f;
                            uv[0] += b[k] * v[k]->uv.x;
                            uv[1] += b[k] * v[k]->uv.y;
                        }
                        float texel[4];
                        Sample(tex, uv[0], uv[1], texel);
                        const float alpha = color[3] * texel[3];
                        float* dst = &canvas.rgb[(size_t(y) * canvas.w + x) * 3];
                        for (int c = 0; c < 3; ++c) {
                            dst[c] = dst[c] * (1.0f - alpha) + color[c] * texel[c] * alpha;
                        }
                    }
                }
            }
        }
    }
}

bool WritePng(const Canvas& canvas, const std::string& path) {
    std::vector<unsigned char> pixels(size_t(canvas.w) * canvas.h * 3);
    for (size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = (unsigned char)std::clamp(int(canvas.rgb[i] * 255.0f + 0.5f), 0, 255);
    }
    size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(pixels.data(), canvas.w, canvas.h, 3, &size);
    if (!png) {
        return false;
    }
    FILE* file = std::fopen(path.c_str(), "wb");
    const bool ok = file && std::fwrite(png, 1, size, file) == size;
    if (file) {
        std::fclose(file);
    }
    mz_free(png);
    return ok;
}

// ---- the page, as Menu() lays the LBPPC look out (BeginSheet / EndSheet), from the row table ----
int failures = 0;
void Check(bool ok, const char* what, float value, float limit) {
    if (!ok) {
        ++failures;
        std::printf("FAIL %s: %.1f (limit %.1f)\n", what, value, limit);
    }
}

void DrawPage(int page, int focused_row, float w, float h) {
    namespace C = Lbp3Ui::Craft;
    const MenuSkin::Layout L = MenuSkin::LayoutFor(w, h);
    const MenuSkin::Skin& skin = MenuSkin::Stitched();
    const float k = L.scale;
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 p0((w - L.sheet.x) * 0.5f, (h - L.sheet.y) * 0.5f), p1(p0.x + L.sheet.x, p0.y + L.sheet.y);
    skin.paint(draw, p0, p1, k);
    // Sidebar.
    const ImVec2 side0(p0.x + 16.0f * k, p0.y + 16.0f * k), side1(side0.x + L.sidebar_w, p1.y - 16.0f * k);
    draw->AddRectFilled(side0, side1, MenuSkin::Panel, 14.0f * k);
    const float title_px = (Lbp3Ui::TitleSize + 3.0f) * k;
    draw->AddText(Lbp3Ui::DisplayBold(), title_px, ImVec2(side0.x + 24.0f * k, side0.y + 25.0f * k), skin.title_shadow,
                  skin.title);
    draw->AddText(Lbp3Ui::DisplayBold(), title_px, ImVec2(side0.x + 24.0f * k, side0.y + 22.0f * k), skin.title_colour,
                  skin.title);
    float y = side0.y + 22.0f * k + title_px * 1.05f;
    if (!L.icons_only) {
        draw->AddText(Lbp3Ui::Hand(), std::max((Lbp3Ui::SmallSize + 4.0f) * k, MenuSkin::MinTextPx),
                      ImVec2(side0.x + 25.0f * k, y), skin.subtitle_colour, skin.subtitle);
    }
    y += 40.0f * k;
    const float item_h = 40.0f * k, item_px = std::max((Lbp3Ui::BodySize + 1.0f) * k, MenuSkin::MinTextPx);
    for (int i = 0; i < MenuRows::PageCount; ++i) {
        const float iw = L.sidebar_w - 32.0f * k;
        const ImVec2 center(side0.x + 16.0f * k + iw * 0.5f, y + item_h * 0.5f);
        const char* name = L.icons_only ? "" : MenuRows::PageName(i);
        if (i == page) {
            constexpr float tilt = -2.0f * 3.14159265f / 180.0f;
            C::Sticker(draw, center, ImVec2(iw - 6.0f * k, item_h - 4.0f * k), tilt, 11.0f * k, skin.tag_fill, C::White,
                       3.0f * k, ImVec2(3.0f * k, 4.0f * k), IM_COL32(0, 0, 0, 80));
            C::TextTurned(draw, Lbp3Ui::Display(), item_px, center, skin.tag_text, name, tilt);
        } else {
            const ImVec2 size = C::TextSize(Lbp3Ui::Display(), item_px, name);
            draw->AddText(Lbp3Ui::Display(), item_px, ImVec2(side0.x + 32.0f * k, center.y - size.y * 0.5f),
                          skin.idle_text, name);
        }
        y += item_h + 2.0f * k;
    }
    // The page column: heading, rows, strip, footer.
    const float col0 = side1.x + 26.0f * k, col1 = p1.x - 16.0f * k - 26.0f * k;
    y = p0.y + 16.0f * k + 18.0f * k;
    draw->AddText(Lbp3Ui::DisplayBold(), L.heading_px, ImVec2(col0, y + 3.0f * k), skin.heading_shadow,
                  MenuRows::PageName(page));
    draw->AddText(Lbp3Ui::DisplayBold(), L.heading_px, ImVec2(col0, y), skin.heading, MenuRows::PageName(page));
    y += L.heading_px + 10.0f * k;
    draw->AddText(Lbp3Ui::Regular(), L.body_px, ImVec2(col0, y), IM_COL32(188, 207, 237, 255), "60 FPS");
    y += L.body_px * 1.6f;
    const float footer_h = L.body_px + 18.0f * k + 34.0f * k;
    const float strip_top = p1.y - 16.0f * k - 18.0f * k - footer_h - L.strip_h;
    ImVec2 sticker;
    MenuSkin::SectionSticker(draw, ImVec2(col0, y + 12.0f * k), "Section", k, &sticker);
    y += 12.0f * k + sticker.y + 10.0f * k;
    const float row_h = L.body_px + 18.0f * k;
    const float label_column = col1 - col0 - 300.0f * k - 16.0f * k;
    int shown = 0;
    MenuRows::Values values;
    values.started_at_30 = true;
    values.frame_gen = 1;
    const MenuRows::Row* focus = nullptr;
    for (int i = 0; i < MenuRows::RowCount; ++i) {
        const MenuRows::Row& row = MenuRows::All()[i];
        if (row.page != page) {
            continue;
        }
        const bool hot = shown == focused_row;
        if (hot) {
            focus = &row;
        }
        if (y + row_h < strip_top - 8.0f * k) {
            const MenuRows::Status status = row.status(values);
            const bool greyed = status.state == MenuRows::State::Greyed;
            draw->AddText(Lbp3Ui::Regular(), L.body_px, ImVec2(col0, y + (row_h - L.body_px) * 0.5f),
                          greyed ? MenuSkin::Greyed : hot ? MenuSkin::Orange : MenuSkin::Cream, row.label);
            // Every other row a switch, the rest a stepper, as the widgets go.
            if (shown % 2 == 0) {
                const float sh = row_h * 0.82f, sw = sh * 1.8f;
                const ImVec2 a(col1 - sw, y + (row_h - sh) * 0.5f), b(col1, y + (row_h + sh) * 0.5f);
                const bool on = shown % 4 == 0;
                draw->AddRectFilled(a, b, greyed ? MenuSkin::Groove : on ? MenuSkin::Orange : MenuSkin::Groove, sh * 0.5f);
                draw->AddRect(a, b, hot ? MenuSkin::Orange : MenuSkin::Lime, sh * 0.5f, 0, (hot ? 2.5f : 1.5f) * k);
                draw->AddCircleFilled(ImVec2(on ? b.x - sh * 0.5f : a.x + sh * 0.5f, a.y + sh * 0.5f),
                                      sh * 0.5f - 3.0f * k, MenuSkin::Cream);
            } else {
                const ImVec2 a(col1 - 300.0f * k, y + 3.0f * k), b(col1, y + row_h - 3.0f * k);
                draw->AddRectFilled(a, b, MenuSkin::Groove, (b.y - a.y) * 0.5f);
                draw->AddRect(a, b, hot ? MenuSkin::Orange : MenuSkin::Lime, (b.y - a.y) * 0.5f, 0, 1.5f * k);
                const char* value = "Medium";
                const ImVec2 size = Lbp3Ui::Regular()->CalcTextSizeA(L.body_px, FLT_MAX, 0.0f, value);
                draw->AddText(Lbp3Ui::Regular(), L.body_px,
                              ImVec2((a.x + b.x - size.x) * 0.5f, (a.y + b.y - size.y) * 0.5f), MenuSkin::Cream, value);
            }
            y += row_h + 4.0f * k;
        }
        ++shown;
    }
    if (focus) {
        MenuSkin::Strip(draw, ImVec2(col0, strip_top), ImVec2(col1, strip_top + L.strip_h), k, focus->description,
                        focus->status(values));
    }
    // Footer: prompt pills.
    float x = col0;
    const float pill_h = (L.body_px + 18.0f * k) * 0.86f, pill_y = strip_top + L.strip_h + 20.0f * k;
    const auto prompt = [&](const char* button, const char* action) {
        x += MenuSkin::PromptPill(draw, ImVec2(x, pill_y), pill_h, k, button, skin) + 7.0f * k;
        const ImVec2 size = C::TextSize(Lbp3Ui::Display(), L.small_px, action);
        draw->AddText(Lbp3Ui::Display(), L.small_px, ImVec2(x + 4.0f * k, pill_y + (pill_h - size.y) * 0.5f),
                      skin.prompt_label, action);
        x += size.x + 30.0f * k;
    };
    prompt("L1", "");
    x -= 30.0f * k;
    prompt("R1", "Page");
    prompt("Circle", "Close");
    prompt("Triangle", "Apply and restart");
    (void)label_column;
}

// The numbers the design asks for (step 7), at one window size.
void CheckLayout(float w, float h) {
    const MenuSkin::Layout L = MenuSkin::LayoutFor(w, h);
    char what[160];
    std::snprintf(what, sizeof(what), "%.0fx%.0f smallest text", w, h);
    Check(std::min(L.small_px, L.body_px) >= MenuSkin::MinTextPx, what, std::min(L.small_px, L.body_px),
          MenuSkin::MinTextPx);
    std::snprintf(what, sizeof(what), "%.0fx%.0f sheet width", w, h);
    Check(L.sheet.x <= w * 0.95f + 0.5f && L.sheet.x <= 1240.0f * L.scale + 0.5f, what, L.sheet.x, w * 0.95f);
    std::snprintf(what, sizeof(what), "%.0fx%.0f sheet height", w, h);
    Check(L.sheet.y <= h * 0.92f + 0.5f && L.sheet.y <= 840.0f * L.scale + 0.5f, what, L.sheet.y, h * 0.92f);
    ImFont* body = Lbp3Ui::Regular();
    const float line = L.body_px * 1.3f;
    const float label_column = L.strip_text_w + 28.0f * L.scale - 300.0f * L.scale - 16.0f * L.scale;
    for (int i = 0; i < MenuRows::RowCount; ++i) {
        const MenuRows::Row& row = MenuRows::All()[i];
        const ImVec2 text = body->CalcTextSizeA(L.body_px, FLT_MAX, L.strip_text_w, row.description);
        std::snprintf(what, sizeof(what), "%.0fx%.0f row \"%s\" description lines", w, h, row.label);
        Check(text.y <= line * 3.0f + 0.5f, what, text.y / line, 3.0f);
        const ImVec2 label = body->CalcTextSizeA(L.body_px, FLT_MAX, 0.0f, row.label);
        std::snprintf(what, sizeof(what), "%.0fx%.0f row \"%s\" label width", w, h, row.label);
        Check(label.x <= label_column, what, label.x, label_column);
        MenuRows::Values variants[4];
        variants[1].started_at_30 = variants[1].mouse_create = variants[1].trophies_forced_off = true;
        variants[1].motion_sensors_off = variants[1].recording_active = true;
        variants[2].frame_rate_fixed_online = variants[2].online = true;
        variants[3].frame_rate_restart = true;
        variants[3].frame_gen = 2;
        variants[3].dlssg_max_multiplier = 4;
        variants[3].create_hooks = true;
        for (const MenuRows::Values& v : variants) {
            const MenuRows::Status status = row.status(v);
            const ImVec2 size = body->CalcTextSizeA(L.small_px, FLT_MAX, 0.0f, status.text.c_str());
            std::snprintf(what, sizeof(what), "%.0fx%.0f row \"%s\" status \"%s\" width", w, h, row.label,
                          status.text.c_str());
            Check(size.x <= L.strip_text_w, what, size.x, L.strip_text_w);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::string folder = argc > 1 ? argv[1] : "";
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    Lbp3Ui::LoadFonts(io);
    struct Size {
        int w, h;
    };
    const Size sizes[] = {{1280, 720}, {1920, 1080}, {3840, 2160}, {1000, 720} /* narrow: icons-only sidebar */};
    const int pages[] = {MenuRows::PageFrameRate, MenuRows::PageCounter, MenuRows::PageGame};
    int written = 0;
    for (const Size& size : sizes) {
        for (int page : pages) {
            io.DisplaySize = ImVec2(float(size.w), float(size.h));
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            if (page == pages[0]) {
                CheckLayout(float(size.w), float(size.h));
            }
            DrawPage(page, 1, float(size.w), float(size.h));
            ImGui::Render();
            ImDrawData* data = ImGui::GetDrawData();
            UpdateTextures(data);
            if (folder.empty()) {
                continue;
            }
            Canvas canvas{size.w, size.h, std::vector<float>(size_t(size.w) * size.h * 3, 0.42f)}; // plain grey
            Rasterize(canvas, data);
            const std::string path = folder + "/menu-" + std::to_string(size.w) + "x" + std::to_string(size.h) + "-" +
                                     MenuRows::PageKey(page) + ".png";
            if (!WritePng(canvas, path)) {
                std::printf("FAIL writing %s\n", path.c_str());
                ++failures;
            } else {
                ++written;
            }
        }
    }
    ImGui::DestroyContext();
    std::printf("menu-preview: %d PNGs, %d check(s) failed\n", written, failures);
    return failures ? 1 : 0;
}
