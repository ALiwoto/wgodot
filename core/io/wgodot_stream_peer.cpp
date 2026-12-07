// wgodot-changes::file

#include "stream_peer.h"

int StreamPeer::put_partial_data_bytes(const Vector<uint8_t> &p_data, int p_offset) {
	ERR_FAIL_COND_V(p_offset < 0 || p_offset > p_data.size(), -ERR_INVALID_PARAMETER);
	if (p_offset == p_data.size()) {
		return 0;
	}
	int sent = 0;
	const Error error = put_partial_data(p_data.ptr() + p_offset, p_data.size() - p_offset, sent);
	return error == OK ? sent : -error;
}

Vector<uint8_t> StreamPeer::get_data_bytes(int p_bytes) {
	Vector<uint8_t> data;
	Error err = data.resize(p_bytes);
	if (err != OK || data.size() != p_bytes) {
		return Vector<uint8_t>();
	}

	if (p_bytes == 0) {
		return data;
	}

	uint8_t *w = data.ptrw();
	get_data(&w[0], p_bytes);
	return data;
}
