// nfsmw - captures of the game image for the native renderer tests. With
// nfsmw_captura_cada_s > 0 it saves a PNG every N seconds in capturas/ next
// to the executable, in native and in emulation mode, to compare the two
// without looking at the screen.

#pragma once

#include <functional>
#include <string>

namespace rex::ui {
class Presenter;
struct RawImage;
}

namespace nfsmw::captura {

// Starts the capture thread if the cvar asks for it. The presenter is requested
// on every capture: it may not exist yet at startup.
void Arrancar(std::function<rex::ui::Presenter*()> obtener_presentador);

// banjo-nx: the same from any source of the presented image (Renut's renderer has no SDK presenter:
// renut::gpu::CaptureFrame). Returns false when there is no image.
using Capturador = std::function<bool(rex::ui::RawImage&)>;
void Arrancar(Capturador capturar);

// banjo_video_clips: records the next 'fotogramas' presented frames as clip_<nombre> in the run's archive.
void PedirClip(std::string nombre, int fotogramas);
bool ClipsEnMarcha();

// Stops the thread (idempotent).
void Parar();

}  // namespace nfsmw::captura
