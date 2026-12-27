#include "plugin.hpp"
#include "PrePlayCommon.hpp"
#include "SampleDecoder.hpp"
#include "ClipboardPath.hpp"
#include <patch.hpp>
#include <osdialog.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

// ============================================================================
// Small helpers
// ============================================================================

static inline float sanitize(float x) { return std::isfinite(x) ? x : 0.f; }
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline int clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

static std::string ppBasename(const std::string& path) {
	std::size_t slash = path.find_last_of("/\\");
	return (slash == std::string::npos) ? path : path.substr(slash + 1);
}
static bool ppFileExists(const std::string& path) { return !path.empty() && system::isFile(path); }
static uint64_t ppFnv1a64(const std::string& s) {
	uint64_t h = 1469598103934665603ULL;
	for (unsigned char c : s) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
	return h;
}
static std::string ppShortHash(const std::string& s) {
	char buf[16];
	std::snprintf(buf, sizeof(buf), "%06x", (unsigned)(ppFnv1a64(s) & 0xFFFFFFULL));
	return std::string(buf);
}
static bool ppCopyFile(const std::string& src, const std::string& dst) {
	if (src.empty() || dst.empty() || src == dst) return false;
	std::ifstream in(src, std::ios::binary);
	if (!in) return false;
	std::ofstream out(dst, std::ios::binary | std::ios::trunc);
	if (!out) return false;
	char buf[32768];
	while (in) {
		in.read(buf, sizeof(buf));
		std::streamsize n = in.gcount();
		if (n > 0) { out.write(buf, n); if (!out) return false; }
	}
	out.flush();
	return (bool)out;
}
static std::string ppPatchDir() {
	if (!APP || !APP->patch) return std::string();
	std::string patchPath = APP->patch->path;
	if (patchPath.empty()) return std::string();
	return system::getDirectory(patchPath);
}

struct Smoother {
	float value = 0.f;
	float coeff = 0.01f;
	void setTime(float seconds, float sampleRate) {
		if (sampleRate <= 0.f || seconds <= 0.f) { coeff = 1.f; return; }
		coeff = 1.f - std::exp(-1.f / (seconds * sampleRate));
	}
	float process(float target) {
		value += (target - value) * coeff;
		if (std::fabs(value) < 1e-15f) value = 0.f;
		return value;
	}
	void reset(float v) { value = v; }
};

// Catmull-Rom cubic interpolation, endpoint-clamped neighbours
// (same pattern as the other Warrior Audio Labs samplers).
static float cubicInterp(const std::vector<float>& d, double pos) {
	if (d.empty()) return 0.f;
	if (!std::isfinite(pos) || pos < 0.0) pos = 0.0;
	if (pos > (double)d.size() - 1.0) pos = (double)d.size() - 1.0;
	int i1 = (int)std::floor(pos);
	int i0 = i1 - 1, i2 = i1 + 1, i3 = i1 + 2;
	auto at = [&](int i) -> float {
		if (i < 0) i = 0;
		if (i >= (int)d.size()) i = (int)d.size() - 1;
		return d[(std::size_t)i];
	};
	float x = (float)(pos - std::floor(pos));
	float a = at(i0), b = at(i1), c = at(i2), dd = at(i3);
	float c0 = b;
	float c1 = 0.5f * (c - a);
	float c2 = a - 2.5f * b + 2.f * c - 0.5f * dd;
	float c3 = 0.5f * (dd - a) + 1.5f * (b - c);
	return sanitize(((c3 * x + c2) * x + c1) * x + c0);
}

// Constant-power pan gains from pan in -1..1.
static void panGains(float pan, float& gl, float& gr) {
	pan = clampf(pan, -1.f, 1.f);
	float a = (pan + 1.f) * (float)M_PI * 0.25f;
	gl = std::cos(a);
	gr = std::sin(a);
}

// Mono rule for a stereo output pair: if only one side is connected it
// carries the mono sum. Returns which side got the mono mix (0 both, 1 left, 2 right).
static void setStereoPair(Output& l, Output& r, float vl, float vr) {
	bool lc = l.isConnected();
	bool rc = r.isConnected();
	if (lc && !rc) {
		l.setVoltage((vl + vr) * 0.5f);
		r.setVoltage(0.f);
	} else if (rc && !lc) {
		l.setVoltage(0.f);
		r.setVoltage((vl + vr) * 0.5f);
	} else {
		l.setVoltage(vl);
		r.setVoltage(vr);
	}
}

// ============================================================================
// Quantities
// ============================================================================

struct GainDbQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		float v = getValue();
		if (v <= getMinValue() + 0.01f) return "-inf";
		return string::f("%.1f", v);
	}
	std::string getUnit() override { return " dB"; }
};

struct PanQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		float v = clampf(getValue(), -100.f, 100.f);
		int pct = (int)std::round(std::fabs(v));
		if (pct <= 0) return "Center";
		if (v < 0.f) return string::f("%d%% left", pct);
		return string::f("%d%% right", pct);
	}
};

struct StemSelectQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		return string::f("Stem %d", clampi((int)std::round(getValue()), 1, 16));
	}
};

struct SceneSelectQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		return string::f("Scene %d", clampi((int)std::round(getValue()), 1, 16));
	}
};

// ============================================================================
// Module
// ============================================================================

struct PrePlay : Module {
	enum ParamId {
		STEM_SELECT_PARAM,
		STEM_PLAY_PARAM,
		STEM_LEVEL_PARAM,
		STEM_MUTE_PARAM,
		STEM_SOLO_PARAM,
		STEM_PAN_PARAM,
		STEM_REVERSE_PARAM,
		SCENE_PARAM,
		XFADE_TIME_PARAM,
		RUN_PARAM,
		RESET_PARAM,
		MASTER_LEVEL_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		SCENE_CV_INPUT,
		RUN_INPUT,
		RESET_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		MASTER_LEFT_OUTPUT,
		MASTER_RIGHT_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		LIGHTS_LEN
	};

	static constexpr int STEMS = PP_STEMS;
	static constexpr int SCENES = 16;

	struct StemMix {
		float level = 1.f;
		bool mute = false;
		bool solo = false;
		float pan = 0.f;
	};

	// Stored state (guarded by dataMutex).
	std::shared_ptr<DecodedSample> stemBuf[STEMS];
	std::string stemPath[STEMS];
	std::string stemRelPath[STEMS];
	bool stemPlay[STEMS];
	bool stemReverse[STEMS];
	StemMix scenes[SCENES][STEMS];
	std::recursive_mutex dataMutex;

	// Playback.
	double phase = 0.0;
	double masterLen = 0.0;
	bool runLatch = false;
	dsp::SchmittTrigger runBtnTrig;
	dsp::SchmittTrigger resetBtnTrig;
	dsp::SchmittTrigger resetInTrig;

	// Crossfade.
	int lastTargetScene = -1;
	float fadeT = 1.f;
	float fromL[STEMS] = {};
	float fromR[STEMS] = {};
	float curL[STEMS] = {};
	float curR[STEMS] = {};
	Smoother playSmooth[STEMS];
	Smoother masterSmooth;

	// Editor sync.
	int editorStem = -1;
	int editorScene = -1;

	PrePlay() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		configParam<StemSelectQuantity>(STEM_SELECT_PARAM, 1.f, 16.f, 1.f, "Select Stem");
		getParamQuantity(STEM_SELECT_PARAM)->snapEnabled = true;
		configSwitch(STEM_PLAY_PARAM, 0.f, 1.f, 1.f, "Stem Play", {"Off", "On"});
		configParam(STEM_LEVEL_PARAM, 0.f, 100.f, 100.f, "Stem Level", "%");
		configSwitch(STEM_MUTE_PARAM, 0.f, 1.f, 0.f, "Stem Mute", {"Off", "On"});
		configSwitch(STEM_SOLO_PARAM, 0.f, 1.f, 0.f, "Stem Solo", {"Off", "On"});
		configParam<PanQuantity>(STEM_PAN_PARAM, -100.f, 100.f, 0.f, "Stem Pan");
		configSwitch(STEM_REVERSE_PARAM, 0.f, 1.f, 0.f, "Stem Reverse", {"Off", "On"});
		configParam<SceneSelectQuantity>(SCENE_PARAM, 1.f, 16.f, 1.f, "Scene");
		getParamQuantity(SCENE_PARAM)->snapEnabled = true;
		configParam(XFADE_TIME_PARAM, 0.f, 10.f, 1.f, "Crossfade Time", " s");
		configButton(RUN_PARAM, "Run");
		configButton(RESET_PARAM, "Reset");
		configParam<GainDbQuantity>(MASTER_LEVEL_PARAM, -90.f, 12.f, 0.f, "Master Level");

		configInput(SCENE_CV_INPUT, "Scene CV");
		configInput(RUN_INPUT, "Run");
		configInput(RESET_INPUT, "Reset");
		configOutput(MASTER_LEFT_OUTPUT, "Master Left");
		configOutput(MASTER_RIGHT_OUTPUT, "Master Right");

		// Explicit defaults: never rely on the engine calling onReset().
		for (int i = 0; i < STEMS; i++) {
			stemPlay[i] = true;
			stemReverse[i] = false;
		}
		rightExpander.producerMessage = new PrePlayMsg();
		rightExpander.consumerMessage = new PrePlayMsg();

		onReset();
		if (APP)
			onSampleRateChange();
	}

	~PrePlay() override {
		delete static_cast<PrePlayMsg*>(rightExpander.producerMessage);
		delete static_cast<PrePlayMsg*>(rightExpander.consumerMessage);
	}

	void onReset() override {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		for (int i = 0; i < STEMS; i++) {
			stemBuf[i].reset();
			stemPath[i].clear();
			stemRelPath[i].clear();
			stemPlay[i] = true;
			stemReverse[i] = false;
			for (int sc = 0; sc < SCENES; sc++) {
				scenes[sc][i].level = 1.f;
				scenes[sc][i].mute = false;
				scenes[sc][i].solo = false;
				scenes[sc][i].pan = 0.f;
			}
		}
		phase = 0.0;
		masterLen = 0.0;
		runLatch = false;
		lastTargetScene = -1;
		fadeT = 1.f;
		for (int i = 0; i < STEMS; i++) { fromL[i] = fromR[i] = curL[i] = curR[i] = 0.f; }
		editorStem = -1;
		editorScene = -1;
		for (auto& sm : playSmooth) sm.reset(1.f);
		masterSmooth.reset(1.f);
		runBtnTrig.reset();
		resetBtnTrig.reset();
		resetInTrig.reset();
	}

	void onSampleRateChange() override {
		float sr = APP->engine->getSampleRate();
		for (auto& sm : playSmooth) sm.setTime(0.01f, sr);
		masterSmooth.setTime(0.02f, sr);
		float db = params[MASTER_LEVEL_PARAM].getValue();
		masterSmooth.reset(db <= -90.f ? 0.f : std::pow(10.f, db / 20.f));
	}

	// ---- stem storage ----
	void recomputeMasterLen() {
		double m = 0.0;
		for (int i = 0; i < STEMS; i++) {
			if (stemBuf[i] && stemBuf[i]->loaded() && stemBuf[i]->sampleRate > 0)
				m = std::max(m, (double)stemBuf[i]->frames() / (double)stemBuf[i]->sampleRate);
		}
		masterLen = m;
	}

	void loadStem(int slot, const std::string& path) {
		if (slot < 0 || slot >= STEMS) return;
		std::shared_ptr<DecodedSample> decoded;
		SampleDecodeFailure failure = SampleDecodeFailure::None;
		bool ok = decodeWavFile(path, decoded, failure);
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!ok || !decoded) return;
		stemBuf[slot] = decoded;
		stemPath[slot] = decoded->path.empty() ? path : decoded->path;
		stemRelPath[slot].clear(); // refreshed on save when the patch path is known
		recomputeMasterLen();
	}

	void clearStem(int slot) {
		if (slot < 0 || slot >= STEMS) return;
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		stemBuf[slot].reset();
		stemPath[slot].clear();
		stemRelPath[slot].clear();
		recomputeMasterLen();
	}

	std::string statusTextFor(int s) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		s = clampi(s, 0, STEMS - 1);
		auto buf = stemBuf[s];
		if (buf && buf->loaded())
			return string::f("Stem %02d: %s, %.1f s, %s, %.1f kHz | Reverse %s",
				s + 1, buf->name.c_str(),
				buf->sampleRate > 0 ? (double)buf->frames() / (double)buf->sampleRate : 0.0,
				buf->channels == 2 ? "stereo" : "mono",
				buf->sampleRate > 0 ? (double)buf->sampleRate / 1000.0 : 0.0,
				stemReverse[s] ? "On" : "Off");
		std::string pathRef = !stemRelPath[s].empty() ? stemRelPath[s] : stemPath[s];
		if (!pathRef.empty())
			return string::f("Stem %02d: Missing sample: %s", s + 1, ppBasename(pathRef).c_str());
		return string::f("Stem %02d: No sample loaded", s + 1);
	}

	std::string loadMenuLabel(int s) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		auto buf = stemBuf[s];
		if (buf && buf->loaded())
			return string::f("Stem %02d: %s (replace...)", s + 1, buf->name.c_str());
		std::string pathRef = !stemRelPath[s].empty() ? stemRelPath[s] : stemPath[s];
		if (!pathRef.empty())
			return string::f("Stem %02d: %s (missing...)", s + 1, ppBasename(pathRef).c_str());
		return string::f("Stem %02d: Load sample...", s + 1);
	}

	bool stemEmptyForClear(int s) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		bool loaded = stemBuf[s] && stemBuf[s]->loaded();
		return !loaded && stemPath[s].empty() && stemRelPath[s].empty();
	}

	// ---- editor sync ----
	void syncEditor() {
		int stem = clampi((int)std::round(params[STEM_SELECT_PARAM].getValue()), 1, STEMS) - 1;
		int scene = clampi((int)std::round(params[SCENE_PARAM].getValue()), 1, SCENES) - 1;
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (stem != editorStem || scene != editorScene) {
			editorStem = stem;
			editorScene = scene;
			params[STEM_PLAY_PARAM].setValue(stemPlay[stem] ? 1.f : 0.f);
			params[STEM_LEVEL_PARAM].setValue(scenes[scene][stem].level * 100.f);
			params[STEM_MUTE_PARAM].setValue(scenes[scene][stem].mute ? 1.f : 0.f);
			params[STEM_SOLO_PARAM].setValue(scenes[scene][stem].solo ? 1.f : 0.f);
			params[STEM_PAN_PARAM].setValue(scenes[scene][stem].pan * 100.f);
			params[STEM_REVERSE_PARAM].setValue(stemReverse[stem] ? 1.f : 0.f);
			playSmooth[stem].reset(stemPlay[stem] ? 1.f : 0.f);
			return;
		}
		stemPlay[stem] = params[STEM_PLAY_PARAM].getValue() > 0.5f;
		scenes[scene][stem].level = clampf(params[STEM_LEVEL_PARAM].getValue() * 0.01f, 0.f, 1.f);
		scenes[scene][stem].mute = params[STEM_MUTE_PARAM].getValue() > 0.5f;
		scenes[scene][stem].solo = params[STEM_SOLO_PARAM].getValue() > 0.5f;
		scenes[scene][stem].pan = clampf(params[STEM_PAN_PARAM].getValue() * 0.01f, -1.f, 1.f);
		stemReverse[stem] = params[STEM_REVERSE_PARAM].getValue() > 0.5f;
	}

	// ---- process ----
	void process(const ProcessArgs& args) override {
		syncEditor();

		// Transport.
		if (runBtnTrig.process(params[RUN_PARAM].getValue())) runLatch = !runLatch;
		bool running = inputs[RUN_INPUT].isConnected()
			? inputs[RUN_INPUT].getVoltage() >= 1.f
			: runLatch;
		if (resetBtnTrig.process(params[RESET_PARAM].getValue())) phase = 0.0;
		if (resetInTrig.process(inputs[RESET_INPUT].getVoltage())) phase = 0.0;

		float directL[STEMS] = {};
		float directR[STEMS] = {};
		float outL = 0.f, outR = 0.f;

		{
			std::lock_guard<std::recursive_mutex> lock(dataMutex);

			// Advance the shared phase.
			if (running && masterLen > 0.0) phase += args.sampleTime;
			if (masterLen <= 0.0) phase = 0.0;
			else if (phase >= masterLen) phase = std::fmod(phase, masterLen);

			// Target scene from knob plus CV.
			float knob = params[SCENE_PARAM].getValue() - 1.f;
			float scenePos = knob;
			if (inputs[SCENE_CV_INPUT].isConnected())
				scenePos = clampf(knob + inputs[SCENE_CV_INPUT].getVoltage() / 10.f * 15.f, 0.f, 15.f);
			int scene = clampi((int)std::round(scenePos), 0, SCENES - 1);

			if (scene != lastTargetScene) {
				if (lastTargetScene < 0) {
					fadeT = 1.f; // first evaluation: start at the target, no fade-in
				} else {
					for (int i = 0; i < STEMS; i++) { fromL[i] = curL[i]; fromR[i] = curR[i]; }
					fadeT = 0.f;
				}
				lastTargetScene = scene;
			}
			float xfadeSec = params[XFADE_TIME_PARAM].getValue();
			if (fadeT < 1.f)
				fadeT = (xfadeSec <= 1e-4f) ? 1.f : std::min(1.f, fadeT + args.sampleTime / xfadeSec);

			bool anySolo = false;
			for (int i = 0; i < STEMS; i++)
				if (scenes[scene][i].solo) { anySolo = true; break; }

			float ft = fadeT;

			for (int i = 0; i < STEMS; i++) {
				StemMix& mx = scenes[scene][i];
				float playG = playSmooth[i].process(stemPlay[i] ? 1.f : 0.f);
				float g = playG * mx.level;
				if (mx.mute) g = 0.f;
				if (anySolo && !mx.solo) g = 0.f;
				float gl, gr;
				panGains(mx.pan, gl, gr);
				float tL = g * gl;
				float tR = g * gr;
				curL[i] = fromL[i] + (tL - fromL[i]) * ft;
				curR[i] = fromR[i] + (tR - fromR[i]) * ft;

				float sl = 0.f, sr = 0.f;
				auto buf = stemBuf[i];
				if (buf && buf->loaded() && buf->sampleRate > 0) {
					double dur = (double)buf->frames() / (double)buf->sampleRate;
					if (phase < dur) {
						double posF = phase * (double)buf->sampleRate;
						if (stemReverse[i]) posF = (double)(buf->frames() - 1) - posF;
						sl = cubicInterp(buf->left, posF);
						sr = cubicInterp(buf->right, posF);
					}
				}
				directL[i] = sl * curL[i];
				directR[i] = sr * curR[i];
				outL += directL[i];
				outR += directR[i];
			}
		}

		// Master level (smoothed).
		float db = params[MASTER_LEVEL_PARAM].getValue();
		float lin = db <= -90.f ? 0.f : std::pow(10.f, db / 20.f);
		float mg = masterSmooth.process(lin);
		outL = sanitize(outL * mg);
		outR = sanitize(outR * mg);

		setStereoPair(outputs[MASTER_LEFT_OUTPUT], outputs[MASTER_RIGHT_OUTPUT], outL, outR);

		// Expander direct outs.
		if (rightExpander.module && rightExpander.module->model == modelPrePlayExpander) {
			auto* msg = reinterpret_cast<PrePlayMsg*>(rightExpander.producerMessage);
			if (msg) {
				msg->valid = true;
				for (int i = 0; i < STEMS; i++) {
					msg->left[i] = directL[i];
					msg->right[i] = directR[i];
				}
				rightExpander.messageFlipRequested = true;
			}
		}
	}

	// ---- portable samples ----
	// File copies happen outside the data lock so the audio thread is never
	// blocked by disk IO during a patch save.
	void preparePortableSamplePaths() {
		const std::string patchDir = ppPatchDir();
		if (patchDir.empty()) return;
		const std::string samplesDir = system::join(patchDir, "Samples");

		struct Job { int slot; std::string source; std::string relPath; std::string absPath; };
		std::vector<Job> jobs;
		{
			std::lock_guard<std::recursive_mutex> lock(dataMutex);
			bool anySource = false;
			for (int s = 0; s < STEMS; s++) {
				if (!stemPath[s].empty() || !stemRelPath[s].empty() || (stemBuf[s] && stemBuf[s]->loaded())) { anySource = true; break; }
			}
			if (!anySource) return;
			for (int s = 0; s < STEMS; s++) {
				Job j;
				j.slot = s;
				j.absPath = stemPath[s];
				j.relPath = stemRelPath[s];
				j.source = stemPath[s];
				if (stemBuf[s] && stemBuf[s]->loaded() && !stemBuf[s]->path.empty())
					j.source = stemBuf[s]->path;
				if (j.source.empty() && !j.relPath.empty()) {
					std::string resolved = system::join(patchDir, j.relPath);
					if (ppFileExists(resolved)) j.source = resolved;
				}
				if (!j.source.empty()) jobs.push_back(j);
			}
		}
		if (jobs.empty()) return;
		system::createDirectories(samplesDir);

		struct Result { int slot; std::string relPath; std::string absPath; };
		std::vector<Result> results;
		for (auto& j : jobs) {
			Result r; r.slot = j.slot; r.absPath = j.absPath;
			std::string samplesPrefix = samplesDir + "/";
			if (j.source.rfind(samplesPrefix, 0) == 0) {
				r.relPath = std::string("Samples/") + j.source.substr(samplesPrefix.size());
				results.push_back(r);
				continue;
			}
			if (!ppFileExists(j.source)) { results.push_back(r); continue; }
			std::string base = ppBasename(j.source);
			if (base.empty()) base = string::f("stem_%02d.wav", j.slot + 1);
			std::string destBase = base;
			std::string dest = system::join(samplesDir, destBase);
			if (ppFileExists(dest) && dest != j.source) {
				std::size_t dot = base.find_last_of('.');
				std::string stem = (dot == std::string::npos) ? base : base.substr(0, dot);
				std::string ext = (dot == std::string::npos) ? std::string() : base.substr(dot);
				destBase = stem + "__" + ppShortHash(j.source) + ext;
				dest = system::join(samplesDir, destBase);
				if (ppFileExists(dest) && dest != j.source) {
					destBase = stem + "__" + ppShortHash(j.source) + string::f("_s%02d", j.slot + 1) + ext;
					dest = system::join(samplesDir, destBase);
				}
			}
			bool ok = ppFileExists(dest) || ppCopyFile(j.source, dest);
			if (ok) r.relPath = std::string("Samples/") + destBase;
			results.push_back(r);
		}
		{
			std::lock_guard<std::recursive_mutex> lock(dataMutex);
			for (auto& r : results) {
				if (!r.relPath.empty()) stemRelPath[r.slot] = r.relPath;
				if (stemPath[r.slot].empty() && !r.absPath.empty()) stemPath[r.slot] = r.absPath;
			}
		}
	}

	// ---- persistence ----
	json_t* dataToJson() override {
		preparePortableSamplePaths();
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		json_t* rootJ = json_object();
		json_t* pathsJ = json_array();
		json_t* relJ = json_array();
		json_t* playJ = json_array();
		json_t* revJ = json_array();
		for (int i = 0; i < STEMS; i++) {
			json_array_append_new(pathsJ, json_string(stemPath[i].c_str()));
			json_array_append_new(relJ, json_string(stemRelPath[i].c_str()));
			json_array_append_new(playJ, json_integer(stemPlay[i] ? 1 : 0));
			json_array_append_new(revJ, json_integer(stemReverse[i] ? 1 : 0));
		}
		json_object_set_new(rootJ, "stemPaths", pathsJ);
		json_object_set_new(rootJ, "stemRelativePaths", relJ);
		json_object_set_new(rootJ, "stemPlay", playJ);
		json_object_set_new(rootJ, "stemReverse", revJ);
		json_t* scenesJ = json_array();
		for (int sc = 0; sc < SCENES; sc++) {
			json_t* sceneJ = json_array();
			for (int i = 0; i < STEMS; i++) {
				json_t* sJ = json_object();
				json_object_set_new(sJ, "level", json_real(scenes[sc][i].level));
				json_object_set_new(sJ, "mute", json_boolean(scenes[sc][i].mute));
				json_object_set_new(sJ, "solo", json_boolean(scenes[sc][i].solo));
				json_object_set_new(sJ, "pan", json_real(scenes[sc][i].pan));
				json_array_append_new(sceneJ, sJ);
			}
			json_array_append_new(scenesJ, sceneJ);
		}
		json_object_set_new(rootJ, "scenes", scenesJ);
		json_object_set_new(rootJ, "selectedStem", json_integer(clampi((int)std::round(params[STEM_SELECT_PARAM].getValue()), 1, STEMS)));
		json_object_set_new(rootJ, "selectedScene", json_integer(clampi((int)std::round(params[SCENE_PARAM].getValue()), 1, SCENES)));
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (!rootJ) return;
		std::string paths[STEMS];
		std::string rels[STEMS];
		{
			std::lock_guard<std::recursive_mutex> lock(dataMutex);
			for (int s = 0; s < STEMS; s++) {
				stemPath[s].clear();
				stemRelPath[s].clear();
				stemBuf[s].reset();
				stemPlay[s] = true;
				stemReverse[s] = false;
				for (int sc = 0; sc < SCENES; sc++) {
					scenes[sc][s].level = 1.f;
					scenes[sc][s].mute = false;
					scenes[sc][s].solo = false;
					scenes[sc][s].pan = 0.f;
				}
			}
			json_t* pathsJ = json_object_get(rootJ, "stemPaths");
			json_t* relJ = json_object_get(rootJ, "stemRelativePaths");
			json_t* playJ = json_object_get(rootJ, "stemPlay");
			json_t* revJ = json_object_get(rootJ, "stemReverse");
			for (int s = 0; s < STEMS; s++) {
				if (pathsJ && json_is_array(pathsJ)) {
					json_t* v = json_array_get(pathsJ, s);
					if (v && json_is_string(v) && json_string_value(v)) stemPath[s] = json_string_value(v);
				}
				if (relJ && json_is_array(relJ)) {
					json_t* v = json_array_get(relJ, s);
					if (v && json_is_string(v) && json_string_value(v)) stemRelPath[s] = json_string_value(v);
				}
				if (playJ && json_is_array(playJ)) {
					json_t* v = json_array_get(playJ, s);
					if (v && json_is_number(v)) stemPlay[s] = json_number_value(v) > 0.5;
				}
				if (revJ && json_is_array(revJ)) {
					json_t* v = json_array_get(revJ, s);
					if (v && json_is_number(v)) stemReverse[s] = json_number_value(v) > 0.5;
				}
				paths[s] = stemPath[s];
				rels[s] = stemRelPath[s];
			}
			json_t* scenesJ = json_object_get(rootJ, "scenes");
			if (scenesJ && json_is_array(scenesJ)) {
				size_t scn = std::min((size_t)SCENES, json_array_size(scenesJ));
				for (size_t sc = 0; sc < scn; sc++) {
					json_t* sceneJ = json_array_get(scenesJ, sc);
					if (!sceneJ || !json_is_array(sceneJ)) continue;
					size_t sn = std::min((size_t)STEMS, json_array_size(sceneJ));
					for (size_t i = 0; i < sn; i++) {
						json_t* sJ = json_array_get(sceneJ, i);
						if (!sJ || !json_is_object(sJ)) continue;
						json_t* v;
						if ((v = json_object_get(sJ, "level")) && json_is_number(v))
							scenes[sc][i].level = clampf((float)json_number_value(v), 0.f, 1.f);
						if ((v = json_object_get(sJ, "mute")))
							scenes[sc][i].mute = json_is_true(v);
						if ((v = json_object_get(sJ, "solo")))
							scenes[sc][i].solo = json_is_true(v);
						if ((v = json_object_get(sJ, "pan")) && json_is_number(v))
							scenes[sc][i].pan = clampf((float)json_number_value(v), -1.f, 1.f);
					}
				}
			}
			json_t* selJ = json_object_get(rootJ, "selectedStem");
			if (selJ && json_is_number(selJ))
				params[STEM_SELECT_PARAM].setValue((float)clampi((int)std::round(json_number_value(selJ)), 1, STEMS));
			json_t* selScJ = json_object_get(rootJ, "selectedScene");
			if (selScJ && json_is_number(selScJ))
				params[SCENE_PARAM].setValue((float)clampi((int)std::round(json_number_value(selScJ)), 1, SCENES));
			editorStem = -1;
			editorScene = -1;
			phase = 0.0;
			runLatch = false;
			lastTargetScene = -1;
			fadeT = 1.f;
			runBtnTrig.reset();
			resetBtnTrig.reset();
			resetInTrig.reset();
		}

		// Decode outside the lock.
		const std::string patchDir = ppPatchDir();
		std::shared_ptr<DecodedSample> decoded[STEMS];
		for (int s = 0; s < STEMS; s++) {
			std::vector<std::string> candidates;
			if (!rels[s].empty() && !patchDir.empty())
				candidates.push_back(system::join(patchDir, rels[s]));
			if (!paths[s].empty())
				candidates.push_back(paths[s]);
			for (size_t ci = 0; ci < candidates.size(); ci++) {
				const std::string& cand = candidates[ci];
				if (cand.empty()) continue;
				bool dup = false;
				for (size_t cj = 0; cj < ci; cj++) { if (candidates[cj] == cand) { dup = true; break; } }
				if (dup) continue;
				SampleDecodeFailure failure = SampleDecodeFailure::None;
				std::shared_ptr<DecodedSample> buf;
				if (decodeWavFile(cand, buf, failure) && buf) { decoded[s] = buf; break; }
			}
		}

		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		for (int s = 0; s < STEMS; s++)
			stemBuf[s] = decoded[s];
		recomputeMasterLen();
	}

};

// ============================================================================
// Widget
// ============================================================================

struct ReadOnlyTextField : ui::TextField {
	std::string lockedText;
	void setLockedText(const std::string& s) {
		if (lockedText == s) return;
		lockedText = s;
		setText(s);
	}
	void step() override {
		if (text != lockedText) setText(lockedText);
		ui::TextField::step();
	}
	void onSelectText(const SelectTextEvent& e) override { (void)e; }

	// Read-only status display: never become Rack's selected widget, because
	// while a ui::TextField is selected RackAccess disables its keyboard
	// commands, including Command+Enter for the module menu.
	void onButton(const ButtonEvent& e) override {
		if (e.button == GLFW_MOUSE_BUTTON_LEFT) {
			// Consuming with a NULL target makes EventState clear selectedWidget.
			e.consume(NULL);
			return;
		}
		if (e.button == GLFW_MOUSE_BUTTON_RIGHT && e.action == GLFW_PRESS) {
			// Right-clicking a read-only status display opens the module menu.
			if (ModuleWidget* mw = getAncestorOfType<ModuleWidget>()) {
				if (mw->module) {
					mw->createContextMenu();
					e.consume(this);
					return;
				}
			}
		}
		ui::TextField::onButton(e);
	}

	void onSelectKey(const SelectKeyEvent& e) override {
		// If this field was selected earlier, restore the module menu shortcut.
		bool menuKey = e.isKeyCommand(GLFW_KEY_ENTER, RACK_MOD_CTRL)
			|| e.isKeyCommand(GLFW_KEY_KP_ENTER, RACK_MOD_CTRL);
#if defined ARCH_MAC
		menuKey = menuKey || e.isKeyCommand(GLFW_KEY_ENTER, GLFW_MOD_CONTROL)
			|| e.isKeyCommand(GLFW_KEY_KP_ENTER, GLFW_MOD_CONTROL);
#endif
		if (e.action == GLFW_PRESS && menuKey) {
			APP->event->setSelectedWidget(NULL);
			if (ModuleWidget* mw = getAncestorOfType<ModuleWidget>())
				mw->createContextMenu();
			e.consume(this);
			return;
		}
		ui::TextField::onSelectKey(e);
	}
};


struct PrePlayWidget : ModuleWidget {
	ReadOnlyTextField* statusField = NULL;

	PrePlayWidget(PrePlay* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/PrePlay.svg")));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		// Transport.
		addParam(createParamCentered<VCVButton>(mm2px(Vec(12, 20)), module, PrePlay::RUN_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(26, 20)), module, PrePlay::RESET_PARAM));
		// Scene group.
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(45, 20)), module, PrePlay::SCENE_PARAM));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(58, 20)), module, PrePlay::SCENE_CV_INPUT));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(72, 20)), module, PrePlay::XFADE_TIME_PARAM));

		// Status display.
		statusField = createWidget<ReadOnlyTextField>(mm2px(Vec(20, 30)));
		statusField->box.size = mm2px(Vec(56, 8));
		addChild(statusField);

		// Stem editor.
		addParam(createParamCentered<RoundBlackSnapKnob>(mm2px(Vec(10, 52)), module, PrePlay::STEM_SELECT_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(22, 52)), module, PrePlay::STEM_PLAY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(34, 52)), module, PrePlay::STEM_LEVEL_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(46, 52)), module, PrePlay::STEM_MUTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(58, 52)), module, PrePlay::STEM_SOLO_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(70, 52)), module, PrePlay::STEM_PAN_PARAM));

		// Lower row.
		addParam(createParamCentered<CKSS>(mm2px(Vec(10, 70)), module, PrePlay::STEM_REVERSE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(28, 70)), module, PrePlay::MASTER_LEVEL_PARAM));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(50, 70)), module, PrePlay::MASTER_LEFT_OUTPUT));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(64, 70)), module, PrePlay::MASTER_RIGHT_OUTPUT));
	}

	void appendContextMenu(Menu* menu) override {
		PrePlay* m = dynamic_cast<PrePlay*>(module);
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("PrePlay"));

		menu->addChild(createSubmenuItem("Load Stem", "", [=](Menu* sub) {
			for (int i = 0; i < PrePlay::STEMS; i++) {
				sub->addChild(createMenuItem(m->loadMenuLabel(i), "", [=]() {
					osdialog_filters* filters = osdialog_filters_parse("WAV:wav");
					char* pathC = osdialog_file(OSDIALOG_OPEN, NULL, NULL, filters);
					osdialog_filters_free(filters);
					if (!pathC) return;
					std::string path = pathC;
					std::free(pathC);
					m->loadStem(i, path);
				}));
			}
		}));
		menu->addChild(createSubmenuItem("Clear Stem", "", [=](Menu* sub) {
			for (int i = 0; i < PrePlay::STEMS; i++) {
				MenuItem* item = createMenuItem(string::f("Stem %02d: Clear sample", i + 1), "", [=]() { m->clearStem(i); });
				item->disabled = m->stemEmptyForClear(i);
				sub->addChild(item);
			}
		}));
		menu->addChild(createSubmenuItem("Paste stem file path from clipboard", "", [=](Menu* sub) {
			for (int i = 0; i < PrePlay::STEMS; i++) {
				sub->addChild(createMenuItem(string::f("Stem %02d: Paste file path from clipboard", i + 1), "", [=]() {
					std::string path = getClipboardFilePath();
					if (!path.empty()) m->loadStem(i, path);
				}));
			}
		}));
	}

		void step() override {
		ModuleWidget::step();
		if (!statusField) return;
		auto* m = dynamic_cast<PrePlay*>(module);
		if (!m) return;
		int stem = clampi((int)std::round(m->params[PrePlay::STEM_SELECT_PARAM].getValue()), 1, PrePlay::STEMS) - 1;
		statusField->setLockedText(m->statusTextFor(stem));
	}
};

Model* modelPrePlay = createModel<PrePlay, PrePlayWidget>("PrePlay");
