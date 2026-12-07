// wgodot-changes::file
#include "video_stream_decoder.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/rendering_server.h"

#ifdef STREAM_DIAGNOSTICS
struct VideoStreamDecoder::Trace {
	PackedInt64Array records;
	int used = 0;
	int dropped = 0;
	Trace() {
		records.resize(8192);
	}
};
#define VIDEO_TRACE(stage, frame, result) _trace(stage, frame, result)
#else
#define VIDEO_TRACE(stage, frame, result) \
	do { \
	} while (0)
#endif

void VideoStreamDecoder::set_diagnostics(bool p_enabled) {
#ifdef STREAM_DIAGNOSTICS
	// The owner invokes this between synchronous decoder operations.
	if (trace) {
		memdelete(trace);
		trace = nullptr;
	}
	if (p_enabled) {
		trace = memnew(Trace);
	}
#endif
}

void VideoStreamDecoder::_trace(int p_stage, int64_t p_frame, int64_t p_result) {
#ifdef STREAM_DIAGNOSTICS
	if (!trace) {
		return;
	}
	if (trace->used + 4 > trace->records.size()) {
		++trace->dropped;
		return;
	}
	int64_t *data = trace->records.ptrw() + trace->used;
	data[0] = OS::get_singleton()->get_ticks_usec();
	data[1] = p_stage;
	data[2] = p_frame;
	data[3] = p_result;
	trace->used += 4;
#endif
}

PackedInt64Array VideoStreamDecoder::take_diagnostics() {
#ifdef STREAM_DIAGNOSTICS
	if (trace) {
		PackedInt64Array result = trace->records.slice(0, trace->used);
		trace->used = 0;
		if (trace->dropped) {
			result.push_back(OS::get_singleton()->get_ticks_usec());
			result.push_back(199); // Explicit decoder-trace overflow.
			result.push_back(0);
			result.push_back(trace->dropped);
			trace->dropped = 0;
		}
		return result;
	}
#endif
	return PackedInt64Array();
}

#if defined(ANDROID_ENABLED) && defined(GLES3_ENABLED)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

struct VideoStreamDecoder::Decoder {
	struct Image {
		AImage *image = nullptr;
		EGLImageKHR texture = EGL_NO_IMAGE_KHR;
		GLsync fence = nullptr;
	};
	AMediaCodec *codec = nullptr;
	AImageReader *reader = nullptr;
	EGLDisplay display = EGL_NO_DISPLAY;
	PFNEGLCREATEIMAGEKHRPROC create_image = nullptr;
	PFNEGLDESTROYIMAGEKHRPROC destroy_image = nullptr;
	PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC native_buffer = nullptr;
	media_status_t (*create_reader)(int32_t, int32_t, int32_t, uint64_t, int32_t, AImageReader **) = nullptr;
	media_status_t (*get_hardware_buffer)(const AImage *, AHardwareBuffer **) = nullptr;
	void (*describe_buffer)(const AHardwareBuffer *, AHardwareBuffer_Desc *) = nullptr;
	Image current;
	LocalVector<Image> retired;
	bool started = false;

	void release(Image &p_image) {
		if (p_image.fence) {
			glDeleteSync(p_image.fence);
		}
		if (p_image.texture != EGL_NO_IMAGE_KHR) {
			destroy_image(display, p_image.texture);
		}
		if (p_image.image) {
			AImage_delete(p_image.image);
		}
		p_image = {};
	}
};
#endif

void VideoStreamDecoder::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_texture"), &VideoStreamDecoder::get_texture);
	ClassDB::bind_method(D_METHOD("get_material"), &VideoStreamDecoder::get_material);
	ClassDB::bind_method(D_METHOD("open", "size", "configuration", "max_packet_bytes"), &VideoStreamDecoder::open, DEFVAL(2 * 1024 * 1024));
	ClassDB::bind_method(D_METHOD("push_packet", "packet", "frame_id"), &VideoStreamDecoder::push_packet);
	ClassDB::bind_method(D_METHOD("advance_frame"), &VideoStreamDecoder::advance_frame);
	ClassDB::bind_method(D_METHOD("get_frame_uv_rect"), &VideoStreamDecoder::get_frame_uv_rect);
	ClassDB::bind_method(D_METHOD("get_error"), &VideoStreamDecoder::get_error);
	ClassDB::bind_method(D_METHOD("close"), &VideoStreamDecoder::close);
	ClassDB::bind_method(D_METHOD("set_diagnostics", "enabled"), &VideoStreamDecoder::set_diagnostics);
	ClassDB::bind_method(D_METHOD("take_diagnostics"), &VideoStreamDecoder::take_diagnostics);
}

void VideoStreamDecoder::_dispatch(const Callable &p_call) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs->is_on_render_thread()) {
		p_call.call();
	} else {
		rs->call_on_render_thread(p_call);
		// Synchronizes CPU commands, not the GPU. Image and pose metadata must
		// advance together even when the engine uses a separate render thread.
		rs->sync();
	}
}

Error VideoStreamDecoder::open(const Vector2i &p_size, const PackedByteArray &p_configuration, int p_max_packet_bytes) {
	ERR_FAIL_COND_V(p_size.x <= 0 || p_size.y <= 0 || p_size.x > 8192 || p_size.y > 8192, ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(p_configuration.size() > 65536, ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(p_max_packet_bytes <= 0 || p_max_packet_bytes > 16 * 1024 * 1024, ERR_INVALID_PARAMETER);
	max_packet_bytes = p_max_packet_bytes;
	texture->set_size(p_size);
	_dispatch(callable_mp(this, &VideoStreamDecoder::_open_rt).bind(p_size, p_configuration, p_max_packet_bytes));
	return operation_result;
}

Error VideoStreamDecoder::push_packet(const PackedByteArray &p_packet, int64_t p_frame_id) {
	ERR_FAIL_COND_V(p_packet.is_empty() || p_packet.size() > max_packet_bytes || p_frame_id <= 0 || p_frame_id > INT64_MAX / 1000, ERR_INVALID_PARAMETER);
	VIDEO_TRACE(120, p_frame_id, p_packet.size());
	_dispatch(callable_mp(this, &VideoStreamDecoder::_push_rt).bind(p_packet, p_frame_id));
	VIDEO_TRACE(125, p_frame_id, operation_result);
	return operation_result;
}

int64_t VideoStreamDecoder::advance_frame() {
	VIDEO_TRACE(130, 0, 0);
	_dispatch(callable_mp(this, &VideoStreamDecoder::_advance_rt));
	VIDEO_TRACE(139, frame_id, operation_result);
	return frame_id;
}

void VideoStreamDecoder::close() {
	_dispatch(callable_mp(this, &VideoStreamDecoder::_close_rt));
}

void VideoStreamDecoder::_fail(const String &p_operation, int p_status) {
	operation_result = FAILED;
	error_message = vformat("Video decoder: %s failed (%d).", p_operation, p_status);
	ERR_PRINT(error_message);
}

void VideoStreamDecoder::_open_rt(Vector2i p_size, PackedByteArray p_configuration, int p_max_packet_bytes) {
	_close_rt();
	error_message = String();
	operation_result = ERR_UNAVAILABLE;
#if defined(ANDROID_ENABLED) && defined(GLES3_ENABLED)
	if (RenderingServer::get_singleton()->get_current_rendering_method() != "gl_compatibility") {
		_fail("hardware video textures require the Compatibility renderer", 0);
		return;
	}
	decoder = memnew(Decoder);
	decoder->display = eglGetCurrentDisplay();
	decoder->create_image = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
	decoder->destroy_image = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
	decoder->native_buffer = reinterpret_cast<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>(eglGetProcAddress("eglGetNativeClientBufferANDROID"));
	// WGodot also runs on Android 24. Resolve the three Android 26 functions
	// only when video is opened, so older devices can still load the engine.
	decoder->create_reader = reinterpret_cast<decltype(decoder->create_reader)>(dlsym(RTLD_DEFAULT, "AImageReader_newWithUsage"));
	decoder->get_hardware_buffer = reinterpret_cast<decltype(decoder->get_hardware_buffer)>(dlsym(RTLD_DEFAULT, "AImage_getHardwareBuffer"));
	decoder->describe_buffer = reinterpret_cast<decltype(decoder->describe_buffer)>(dlsym(RTLD_DEFAULT, "AHardwareBuffer_describe"));
	if (!decoder->create_reader || !decoder->get_hardware_buffer || !decoder->describe_buffer) {
		_fail("hardware video requires Android 26 or newer", 0);
		_close_rt();
		return;
	}
	if (decoder->display == EGL_NO_DISPLAY || !decoder->create_image || !decoder->destroy_image || !decoder->native_buffer) {
		_fail("EGL hardware-buffer import is unavailable", eglGetError());
		_close_rt();
		return;
	}
	media_status_t status = decoder->create_reader(p_size.x, p_size.y, AIMAGE_FORMAT_PRIVATE, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 8, &decoder->reader);
	if (status != AMEDIA_OK) {
		_fail("create image reader", status);
		_close_rt();
		return;
	}
	ANativeWindow *window = nullptr;
	status = AImageReader_getWindow(decoder->reader, &window);
	decoder->codec = AMediaCodec_createDecoderByType("video/avc");
	if (status != AMEDIA_OK || !decoder->codec) {
		_fail("create H264 decoder surface", status);
		_close_rt();
		return;
	}
	AMediaFormat *format = AMediaFormat_new();
	AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, "video/avc");
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, p_size.x);
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, p_size.y);
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, p_max_packet_bytes);
	AMediaFormat_setInt32(format, "low-latency", 1);
	if (!p_configuration.is_empty()) {
		AMediaFormat_setBuffer(format, "csd-0", p_configuration.ptr(), p_configuration.size());
	}
	status = AMediaCodec_configure(decoder->codec, format, window, nullptr, 0);
	AMediaFormat_delete(format);
	if (status == AMEDIA_OK) {
		status = AMediaCodec_start(decoder->codec);
		decoder->started = status == AMEDIA_OK;
	}
	if (status != AMEDIA_OK) {
		_fail("start H264 decoder", status);
		_close_rt();
		return;
	}
	operation_result = OK;
#else
	error_message = "Hardware stream decoding is currently available on Android with the Compatibility renderer.";
#endif
}

void VideoStreamDecoder::_push_rt(PackedByteArray p_packet, int64_t p_frame_id) {
	VIDEO_TRACE(121, p_frame_id, 0);
	operation_result = ERR_UNCONFIGURED;
#if defined(ANDROID_ENABLED) && defined(GLES3_ENABLED)
	if (!decoder || !decoder->started || !error_message.is_empty()) {
		return;
	}
	const ssize_t index = AMediaCodec_dequeueInputBuffer(decoder->codec, 0);
	VIDEO_TRACE(122, p_frame_id, index);
	if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
		operation_result = ERR_BUSY;
		return;
	}
	if (index < 0) {
		_fail("dequeue input", index);
		return;
	}
	size_t capacity = 0;
	uint8_t *buffer = AMediaCodec_getInputBuffer(decoder->codec, index, &capacity);
	if (!buffer || capacity < size_t(p_packet.size())) {
		_fail("encoded frame exceeds codec input capacity", capacity);
		return;
	}
	memcpy(buffer, p_packet.ptr(), p_packet.size());
	// A frame ID is an opaque token, not a clock. Android converts its nominal
	// microseconds to image nanoseconds; advance_frame reverses only that scale.
	VIDEO_TRACE(123, p_frame_id, 0);
	const media_status_t status = AMediaCodec_queueInputBuffer(decoder->codec, index, 0, p_packet.size(), p_frame_id, 0);
	VIDEO_TRACE(124, p_frame_id, status);
	if (status != AMEDIA_OK) {
		_fail("queue input", status);
		return;
	}
	operation_result = OK;
#endif
}

void VideoStreamDecoder::_advance_rt() {
	VIDEO_TRACE(131, 0, 0);
	frame_id = 0;
#if defined(ANDROID_ENABLED) && defined(GLES3_ENABLED)
	if (!decoder || !decoder->started || !error_message.is_empty()) {
		return;
	}
	for (uint32_t i = 0; i < decoder->retired.size();) {
		const GLenum ready = glClientWaitSync(decoder->retired[i].fence, 0, 0);
		if (ready == GL_WAIT_FAILED) {
			_fail("wait for video texture reuse", glGetError());
			return;
		}
		if (ready == GL_ALREADY_SIGNALED || ready == GL_CONDITION_SATISFIED) {
			decoder->release(decoder->retired[i]);
			decoder->retired.remove_at(i);
		} else {
			++i;
		}
	}
	if (decoder->retired.size() >= 4) {
		VIDEO_TRACE(132, 0, decoder->retired.size());
		return;
	}
	for (int i = 0; i < 3; ++i) {
		AMediaCodecBufferInfo info = {};
		const ssize_t index = AMediaCodec_dequeueOutputBuffer(decoder->codec, &info, 0);
		VIDEO_TRACE(133, info.presentationTimeUs, index);
		if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
			break;
		}
		if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED || index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
			continue;
		}
		if (index < 0) {
			_fail("dequeue output", index);
			return;
		}
		const media_status_t status = AMediaCodec_releaseOutputBuffer(decoder->codec, index, true);
		VIDEO_TRACE(134, info.presentationTimeUs, status);
		if (status != AMEDIA_OK) {
			_fail("release decoded frame", status);
			return;
		}
		// Render one output before acquiring the image. Draining the entire codec
		// first can fill the Surface queue and block the engine's render thread.
		break;
	}
	Decoder::Image next;
	media_status_t status = AImageReader_acquireLatestImage(decoder->reader, &next.image);
	VIDEO_TRACE(135, 0, status);
	if (status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE) {
		return;
	}
	if (status != AMEDIA_OK) {
		_fail("acquire decoded image", status);
		return;
	}
	AHardwareBuffer *buffer = nullptr;
	int64_t timestamp = 0;
	AImageCropRect crop = {};
	status = decoder->get_hardware_buffer(next.image, &buffer);
	if (status == AMEDIA_OK) {
		status = AImage_getTimestamp(next.image, &timestamp);
	}
	if (status == AMEDIA_OK) {
		status = AImage_getCropRect(next.image, &crop);
	}
	if (status != AMEDIA_OK || !buffer) {
		decoder->release(next);
		_fail("read decoded image metadata", status);
		return;
	}
	const EGLint attributes[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
	VIDEO_TRACE(136, timestamp / 1000, 0);
	next.texture = decoder->create_image(decoder->display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, decoder->native_buffer(buffer), attributes);
	if (next.texture == EGL_NO_IMAGE_KHR) {
		decoder->release(next);
		_fail("import decoded hardware buffer", eglGetError());
		return;
	}
	if (decoder->current.image) {
		decoder->current.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
		if (!decoder->current.fence) {
			decoder->release(next);
			_fail("protect decoded image lifetime", glGetError());
			return;
		}
		decoder->retired.push_back(decoder->current);
	}
	decoder->current = next;
	texture->set_external_buffer_id(reinterpret_cast<uint64_t>(next.texture));
	AHardwareBuffer_Desc description = {};
	decoder->describe_buffer(buffer, &description);
	frame_uv_rect = Rect2(float(crop.left) / description.width, float(crop.top) / description.height,
			float(crop.right - crop.left) / description.width, float(crop.bottom - crop.top) / description.height);
	material->set_shader_parameter_vector4("image_rect", Vector4(frame_uv_rect.position.x, frame_uv_rect.position.y, frame_uv_rect.size.x, frame_uv_rect.size.y));
	frame_id = timestamp / 1000;
	VIDEO_TRACE(138, frame_id, 0);
#endif
}

void VideoStreamDecoder::_close_rt() {
#if defined(ANDROID_ENABLED) && defined(GLES3_ENABLED)
	if (decoder) {
		// Forget the imported EGL handle before destroying it. Drivers can reuse
		// that address after reopening; ExternalTexture otherwise treats the new
		// image as unchanged and leaves the old image bound to its GL texture.
		texture->set_external_buffer_id(0);
		// A mode/session boundary may wait once; steady-state decoding only polls
		// fences and keeps a fixed number of images alive until GPU use finishes.
		if (decoder->current.image || !decoder->retired.is_empty()) {
			glFinish();
		}
		decoder->release(decoder->current);
		for (Decoder::Image &image : decoder->retired) {
			decoder->release(image);
		}
		if (decoder->codec) {
			if (decoder->started) {
				AMediaCodec_stop(decoder->codec);
			}
			AMediaCodec_delete(decoder->codec);
		}
		if (decoder->reader) {
			AImageReader_delete(decoder->reader);
		}
		memdelete(decoder);
		decoder = nullptr;
	}
#endif
	frame_id = 0;
	frame_uv_rect = Rect2(0, 0, 1, 1);
}

VideoStreamDecoder::VideoStreamDecoder() {
	texture.instantiate();
	Ref<Shader> shader;
	shader.instantiate();
	// ExternalTexture requires an external sampler. CanvasItem's built-in
	// TEXTURE is a sampler2D and cannot sample Android hardware video images.
	shader->set_code(R"(shader_type canvas_item;
render_mode unshaded;
uniform samplerExternalOES video_image : filter_linear, repeat_disable;
uniform vec4 image_rect = vec4(0.0, 0.0, 1.0, 1.0);
void fragment() {
    COLOR = vec4(texture(video_image, image_rect.xy + UV * image_rect.zw).rgb, 1.0);
}
)");
	material.instantiate();
	material->set_shader(shader);
	material->set_shader_parameter_texture("video_image", texture);
}

VideoStreamDecoder::~VideoStreamDecoder() {
	if (RenderingServer::get_singleton()) {
		close();
	}
	set_diagnostics(false);
}
