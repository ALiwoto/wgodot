// wgodot-changes::file
#pragma once

#include "external_texture.h"
#include "material.h"

// Incremental hardware H264 decoding for a live stream. The application owns
// transport and frame metadata; frame IDs survive decoding without conversion
// into wall-clock time. Native images never pass through a GDScript byte array.
class VideoStreamDecoder : public RefCounted {
	GDCLASS(VideoStreamDecoder, RefCounted);
	Ref<ExternalTexture> texture;
	Ref<ShaderMaterial> material;

	struct Decoder;
	Decoder *decoder = nullptr;
	String error_message;
	Error operation_result = OK;
	int64_t frame_id = 0;
	int max_packet_bytes = 2 * 1024 * 1024;
	Rect2 frame_uv_rect = Rect2(0, 0, 1, 1);
	// Main-thread calls synchronize _dispatch before reading this trace.
	struct Trace;
	Trace *trace = nullptr;
	void _trace(int p_stage, int64_t p_frame, int64_t p_result = 0);

	void _dispatch(const Callable &p_call);
	void _open_rt(Vector2i p_size, PackedByteArray p_configuration, int p_max_packet_bytes);
	void _push_rt(PackedByteArray p_packet, int64_t p_frame_id);
	void _advance_rt();
	void _close_rt();
	void _fail(const String &p_operation, int p_status);

protected:
	static void _bind_methods();

public:
	VideoStreamDecoder();
	Ref<ExternalTexture> get_texture() const { return texture; }
	Ref<ShaderMaterial> get_material() const { return material; }
	Error open(const Vector2i &p_size, const PackedByteArray &p_configuration, int p_max_packet_bytes = 2 * 1024 * 1024);
	Error push_packet(const PackedByteArray &p_packet, int64_t p_frame_id);
	int64_t advance_frame();
	Rect2 get_frame_uv_rect() const { return frame_uv_rect; }
	String get_error() const { return error_message; }
	void close();
	void set_diagnostics(bool p_enabled);
	PackedInt64Array take_diagnostics();
	~VideoStreamDecoder();
};
