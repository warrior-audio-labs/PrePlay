#include "plugin.hpp"
#include "PrePlayCommon.hpp"

static inline void ppSetStereoPair(Output& l, Output& r, float vl, float vr) {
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

struct PrePlayExpander : Module {
	enum OutputId {
		ENUMS(STEM_OUTPUT, PP_STEMS * 2),
		OUTPUTS_LEN
	};
	enum LightId {
		LIGHTS_LEN
	};

	PrePlayExpander() {
		config(0, 0, OUTPUTS_LEN, LIGHTS_LEN);
		for (int i = 0; i < PP_STEMS; i++) {
			configOutput(STEM_OUTPUT + i * 2, string::f("Stem %d Direct Left Output", i + 1));
			configOutput(STEM_OUTPUT + i * 2 + 1, string::f("Stem %d Direct Right Output", i + 1));
		}
		leftExpander.producerMessage = new PrePlayMsg();
		leftExpander.consumerMessage = new PrePlayMsg();
	}
	~PrePlayExpander() override {
		delete static_cast<PrePlayMsg*>(leftExpander.producerMessage);
		delete static_cast<PrePlayMsg*>(leftExpander.consumerMessage);
	}

	void process(const ProcessArgs& args) override {
		(void)args;
		bool valid = false;
		PrePlayMsg* msg = nullptr;
		if (leftExpander.module && leftExpander.module->model == modelPrePlay) {
			msg = reinterpret_cast<PrePlayMsg*>(leftExpander.consumerMessage);
			if (msg && msg->magic == PP_MSG_MAGIC && msg->version == PP_MSG_VERSION && msg->valid)
				valid = true;
		}
		for (int i = 0; i < PP_STEMS; i++) {
			float l = valid ? msg->left[i] : 0.f;
			float r = valid ? msg->right[i] : 0.f;
			ppSetStereoPair(outputs[STEM_OUTPUT + i * 2], outputs[STEM_OUTPUT + i * 2 + 1], l, r);
		}
	}
};

struct PrePlayExpanderWidget : ModuleWidget {
	PrePlayExpanderWidget(PrePlayExpander* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/PrePlayExpander.svg")));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		for (int i = 0; i < PP_STEMS; i++) {
			int col = (i < 8) ? 0 : 2;
			int row = (i < 8) ? i : i - 8;
			float xL = 8.f + (float)col * 13.f;
			float xR = xL + 13.f;
			float y = 26.f + (float)row * 12.f;
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(xL, y)), module, PrePlayExpander::STEM_OUTPUT + i * 2));
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(xR, y)), module, PrePlayExpander::STEM_OUTPUT + i * 2 + 1));
		}
	}
};

Model* modelPrePlayExpander = createModel<PrePlayExpander, PrePlayExpanderWidget>("PrePlayExpander");
