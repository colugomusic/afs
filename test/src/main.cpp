#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "afs.hpp"
#include "doctest.h"
#include <chrono>

static const auto TEST_MP3 = std::filesystem::path{ASSETS_DIR} / "test.mp3";
static const auto TEST_WAV = std::filesystem::path{ASSETS_DIR} / "test.wav";

TEST_CASE("compiles") {
	static constexpr auto CHUNK_SIZE  = afs::DEFAULT_CHUNK_SIZE;
	static constexpr auto BUFFER_SIZE = 64;
	using streamer = afs::streamer<audiorw::stream_item_from_fs_path, std::jthread, std::stop_token, CHUNK_SIZE, BUFFER_SIZE>;
	if (const auto format_hint = audiorw::make_format_hint(TEST_WAV, true)) {
		auto stream = audiorw::stream::item::from(TEST_WAV, *format_hint);
		auto test_streamer = streamer{ez::ui, std::move(stream)};
		auto L             = std::array<float, BUFFER_SIZE>{0.0f};
		auto R             = std::array<float, BUFFER_SIZE>{0.0f};
		auto signal        = afs::output_signal{L.data(), R.data()};
		test_streamer.process(ez::audio, 44100, signal);
		test_streamer.seek(ez::ui, {100});
		const auto header  = test_streamer.get_header(ez::ui);
		const auto frs     = test_streamer.get_estimated_frame_count(ez::ui);
		const auto playing = test_streamer.is_playing(ez::ui);
	}
}

// Runs the loader thread and blocks until it has loaded its first chunk.
// This forces the loader to run as early as possible after the streamer
// launches it, so it can see the model before the streamer has set it up.
struct thread_that_waits_for_first_chunk {
	thread_that_waits_for_first_chunk() = default;
	template <typename Fn, typename Loader, typename Shared>
	thread_that_waits_for_first_chunk(Fn fn, Loader loader, Shared shared)
		: thread_{fn, loader, shared}
	{
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
		while (shared->model.read(ez::nort).loaded_chunks.size() == 0) {
			if (std::chrono::steady_clock::now() > deadline) { break; }
			std::this_thread::yield();
		}
	}
private:
	std::jthread thread_;
};

[[nodiscard]] static
auto is_chunk_loaded(const auto& streamer, size_t chunk_idx) -> bool {
	auto loaded = std::vector<bool>{};
	streamer.get_chunk_info(ez::ui,
		[&](size_t n) { loaded.reserve(n); },
		[&](size_t n, bool v) { loaded.resize(n, v); },
		[&](size_t i, bool v) { loaded[i] = v; });
	return chunk_idx < loaded.size() && loaded[chunk_idx];
}

TEST_CASE("loader thread sees the file header even if it starts immediately") {
	static constexpr auto CHUNK_SIZE  = afs::DEFAULT_CHUNK_SIZE;
	static constexpr auto BUFFER_SIZE = 64;
	using streamer = afs::streamer<audiorw::stream_item_from_fs_path, thread_that_waits_for_first_chunk, std::stop_token, CHUNK_SIZE, BUFFER_SIZE>;
	const auto format_hint = audiorw::make_format_hint(TEST_WAV, true);
	REQUIRE(format_hint.has_value());
	auto stream        = audiorw::stream::item::from(TEST_WAV, *format_hint);
	auto test_streamer = streamer{ez::ui, std::move(stream)};
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
	while (!is_chunk_loaded(test_streamer, 0)) {
		REQUIRE(std::chrono::steady_clock::now() < deadline);
		std::this_thread::yield();
	}
	auto L      = std::array<float, BUFFER_SIZE>{0.0f};
	auto R      = std::array<float, BUFFER_SIZE>{0.0f};
	auto signal = afs::output_signal{L.data(), R.data()};
	CHECK_NOTHROW(test_streamer.process(ez::audio, 44100, signal));
}
