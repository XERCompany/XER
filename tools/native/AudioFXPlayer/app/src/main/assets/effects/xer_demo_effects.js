REGISTER_EFFECT({
  id: "js.gain",
  name: "JS Gain",
  parameters: [{ name: "gain", default: 0.8 }],
  process(buffer, parameters) {
    const gain = parameters.gain;
    for (let i = 0; i < buffer.length; ++i) {
      buffer.writeSample(i, buffer.readSample(i) * gain);
    }
  }
});

REGISTER_EFFECT({
  id: "js.tremolo",
  name: "JS Tremolo",
  parameters: [
    { name: "rate", default: 5.0 },
    { name: "depth", default: 0.65 }
  ],
  process(buffer, parameters) {
    const frames = Math.floor(buffer.length / buffer.channels);
    for (let frame = 0; frame < frames; ++frame) {
      const phase = 2.0 * Math.PI * parameters.rate * frame / buffer.sampleRate;
      const amount = 1.0 - parameters.depth * (0.5 + 0.5 * Math.sin(phase));
      for (let channel = 0; channel < buffer.channels; ++channel) {
        buffer.write(channel, frame, buffer.read(channel, frame) * amount);
      }
    }
  }
});

REGISTER_EFFECT({
  id: "js.bitcrush",
  name: "JS Bitcrusher",
  parameters: [{ name: "bits", default: 8.0 }],
  process(buffer, parameters) {
    const levels = Math.pow(2.0, Math.max(2.0, parameters.bits));
    for (let i = 0; i < buffer.length; ++i) {
      const x = Math.max(-1.0, Math.min(1.0, buffer.readSample(i)));
      buffer.writeSample(i, Math.round((x + 1.0) * 0.5 * levels) / levels * 2.0 - 1.0);
    }
  }
});

REGISTER_EFFECT({
    id: "js.bridgegain",
    name: "XER bridge gain",
    parameters: [{ name: "gain", default: 0.8 }],
    process(buffer, parameters) {
        const response = XER.invoke("audio", "customAlgorithms", {});
        if (!response || response.ok !== true || !Array.isArray(response.result)) {
            throw new Error("XER.invoke audio/customAlgorithms failed");
        }
        const gain = parameters.gain === undefined ? 0.8 : parameters.gain;
        const nativeSupport = Math.min(0.15, response.result.length * 0.001);
        for (let i = 0; i < buffer.length; i++) {
            buffer.writeSample(i, buffer.readSample(i) * (gain + nativeSupport));
        }
    }
});
