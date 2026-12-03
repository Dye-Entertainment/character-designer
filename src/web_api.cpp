#include "designer_app.h"

#include "compiled/warning_off.h"
#include <cstdlib>
#include <cstring>
#include <string>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define WEB_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define WEB_EXPORT
#endif
#include "compiled/warning_on.h"

extern "C"
{
WEB_EXPORT Int32 cd_set_config(const char *json)
{
    auto *app = DesignerApp::GetInstance();
    return app != nullptr && json != nullptr && app->SetConfig(json) ? 1 : 0;
}

WEB_EXPORT void cd_set_face_photo(const UInt8 *rgba, const Int32 width, const Int32 height)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetFacePhoto(rgba, width, height);
    }
}

// view: 0 front, 1 right side, 2 left side (side views look to the right of the image). A null
// pointer clears the view. Call cd_update_face afterwards to rebuild the head.
WEB_EXPORT void cd_set_face_view(const Int32 view, const UInt8 *rgba, const Int32 width,
                                 const Int32 height)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetFaceView(view, rgba, width, height);
    }
}

// view: as cd_set_face_view. The head picture of the view: the same picture zoomed out by
// HEAD_VIEW_SCALE (face_scan.h) and not cut to the face, so the head outline and the hair can be
// traced. A null pointer clears it. Call cd_update_face afterwards.
WEB_EXPORT void cd_set_head_view(const Int32 view, const UInt8 *rgba, const Int32 width,
                                 const Int32 height)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetHeadView(view, rgba, width, height);
    }
}

// Landmark dots placed by hand on a view: `count` (u, v) pairs, see DesignerApp::SetFaceDots.
// A count of 0 clears them. Call cd_update_face afterwards.
WEB_EXPORT void cd_set_face_dots(const Int32 view, const Float *values, const Int32 count)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetFaceDots(view, values, count);
    }
}

WEB_EXPORT void cd_update_face()
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->UpdateFace();
    }
}

WEB_EXPORT void cd_clear_face_photo()
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->ClearFacePhoto();
    }
}

WEB_EXPORT void cd_set_camera(const Float yaw, const Float pitch, const Float distance,
                              const Float target_y)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetCamera(OrbitCamera{yaw, pitch, distance, target_y});
    }
}

WEB_EXPORT void cd_resize(const Int32 width, const Int32 height)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->Resize(width, height);
    }
}

WEB_EXPORT void cd_set_retro(const Int32 enabled)
{
    if (auto *app = DesignerApp::GetInstance())
    {
        app->SetRetro(enabled != 0);
    }
}

WEB_EXPORT UInt32 cd_export_glb()
{
    auto *app = DesignerApp::GetInstance();
    return app != nullptr ? app->ExportGlb() : 0;
}

WEB_EXPORT UInt32 cd_export_atlas_png()
{
    auto *app = DesignerApp::GetInstance();
    return app != nullptr ? app->ExportAtlasPng() : 0;
}

WEB_EXPORT const UInt8 *cd_export_data()
{
    auto *app = DesignerApp::GetInstance();
    return app != nullptr ? app->GetExportData() : nullptr;
}

WEB_EXPORT UInt32 cd_triangle_count()
{
    auto *app = DesignerApp::GetInstance();
    return app != nullptr ? app->GetTriangleCount() : 0;
}

WEB_EXPORT char *cd_get_config()
{
    auto *app = DesignerApp::GetInstance();
    const std::string json = app != nullptr ? app->GetConfigJson() : std::string("{}");
    char *result = static_cast<char *>(std::malloc(json.size() + 1));
    std::memcpy(result, json.c_str(), json.size() + 1);
    return result;
}

// JSON of the face structure the head is built from: the scanned photo's, or the default one,
// and under "dots" the landmark dots of each view (placed by hand, or where the scan found them).
WEB_EXPORT char *cd_get_face_shape()
{
    auto *app = DesignerApp::GetInstance();
    const std::string json = app != nullptr ? app->GetFaceShapeJson() : std::string("{}");
    char *result = static_cast<char *>(std::malloc(json.size() + 1));
    std::memcpy(result, json.c_str(), json.size() + 1);
    return result;
}
}

