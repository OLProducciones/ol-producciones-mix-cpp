// Ol Producciones Mix (C++) - decodificador de archivos a float32 estéreo 48 kHz
// con Media Foundation. Compartido por el motor y por la cadena de efectos.
// Creado por Osvaldo Luis Ortiz Martínez.
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <string>
#include <cstring>

namespace audio {

// Decodificador de un archivo a float32 estéreo 48 kHz con Media Foundation.
class Decodificador {
    static const int kCan = 2;
    static const int kMues = 48000;

public:
    IMFSourceReader* rd = nullptr;
    bool fin = false;

    ~Decodificador() { Cerrar(); }

    bool Abrir(const std::wstring& ruta, std::wstring& error) {
        IMFAttributes* attrs = nullptr;
        HRESULT hr = MFCreateAttributes(&attrs, 1);
        if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(ruta.c_str(), attrs, &rd);
        if (attrs) attrs->Release();
        if (FAILED(hr)) { error = L"No se pudo abrir el archivo."; return false; }

        // Solo la primera pista de audio.
        rd->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        rd->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

        IMFMediaType* tipo = nullptr;
        hr = MFCreateMediaType(&tipo);
        if (SUCCEEDED(hr)) hr = tipo->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED(hr)) hr = tipo->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        if (SUCCEEDED(hr)) hr = tipo->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kCan);
        if (SUCCEEDED(hr)) hr = tipo->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kMues);
        if (SUCCEEDED(hr)) hr = tipo->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
        if (SUCCEEDED(hr)) hr = tipo->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kCan * 4);
        if (SUCCEEDED(hr)) hr = tipo->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kMues * kCan * 4);
        if (SUCCEEDED(hr)) hr = rd->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, tipo);
        if (tipo) tipo->Release();
        if (FAILED(hr)) { error = L"Formato de audio no soportado."; Cerrar(); return false; }
        return true;
    }

    double Duracion() {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        double d = 0;
        if (SUCCEEDED(rd->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,
                                                   MF_PD_DURATION, &pv))) {
            d = pv.uhVal.QuadPart / 10000000.0;
        }
        PropVariantClear(&pv);
        return d;
    }

    void IrA(double seg) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        pv.vt = VT_I8;
        pv.hVal.QuadPart = (LONGLONG)(seg * 10000000.0);
        rd->SetCurrentPosition(GUID_NULL, pv);
        PropVariantClear(&pv);
        fin = false;
    }

    // Llena dst (frames de 2 canales) con audio decodificado. Devuelve frames leídos.
    UINT32 Leer(float* dst, UINT32 frames) {
        if (!rd || fin) return 0;
        UINT32 puestos = 0;
        while (puestos < frames) {
            IMFSample* sample = nullptr;
            DWORD flags = 0;
            HRESULT hr = rd->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0,
                                        nullptr, &flags, nullptr, &sample);
            if (FAILED(hr)) { fin = true; break; }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { fin = true; if (sample) sample->Release(); break; }
            if (!sample) { if (flags & MF_SOURCE_READERF_STREAMTICK) continue; break; }
            IMFMediaBuffer* buf = nullptr;
            sample->ConvertToContiguousBuffer(&buf);
            sample->Release();
            if (!buf) continue;
            BYTE* datos = nullptr;
            DWORD largo = 0;
            buf->Lock(&datos, nullptr, &largo);
            UINT32 framesBuf = largo / (kCan * 4);
            UINT32 caben = frames - puestos;
            UINT32 copiar = (framesBuf < caben) ? framesBuf : caben;
            memcpy(dst + (size_t)puestos * kCan, datos, (size_t)copiar * kCan * 4);
            buf->Unlock();
            buf->Release();
            puestos += copiar;
            if (copiar < framesBuf) { /* descarta el resto; poco frecuente */ }
        }
        return puestos;
    }

    void Cerrar() {
        if (rd) { rd->Release(); rd = nullptr; }
    }
};
} // namespace audio
