#include <JuceHeader.h>
using namespace juce;
struct K { const char* id; const char* name; float lo, hi, def, skew; };
static const K knobs[] = {
 {"tune","Tune",-12,12,0,1},{"fine","Fine",-100,100,0,1},{"coarse","Coarse",-24,24,0,1},{"trans","Transpose",-24,24,0,1},
 {"start","Start",0,1,0,1},{"end","End",0,1,1,1},{"ls","Loop Start",0,1,0,1},{"le","Loop End",0,1,1,1},
 {"cut","Cutoff",20,20000,20000,.25f},{"res","Resonance",.1f,10,.707f,.5f},{"fenv","Filter Env",-100,100,0,1},{"kf","Key Follow",0,100,0,1},
 {"vf","Vel>Filter",0,100,0,1},{"porta","Porta",0,2,0,.5f},{"low","Low Key",0,127,0,1},{"high","High Key",0,127,127,1},
 {"a1","Attack",.001f,5,.005f,.4f},{"d1","Decay",.001f,5,.5f,.4f},{"s1","Sustain",0,1,1,1},{"r1","Release",.001f,10,.1f,.4f},
 {"a2","F Attack",.001f,5,.005f,.4f},{"d2","F Decay",.001f,5,.5f,.4f},{"s2","F Sustain",0,1,0,1},{"r2","F Release",.001f,10,.3f,.4f},
 {"lr","LFO Rate",.05f,20,2.5f,.5f},{"lp","LFO>Pitch",0,12,0,.5f},{"lf","LFO>Filter",0,4,0,1},{"la","LFO>Amp",0,1,0,1},
 {"vol","Volume",0,1,.8f,1},{"pan","Pan",-1,1,0,1},{"rev","Reverb",0,100,0,1}};

struct Proc : AudioProcessor {
  AudioProcessorValueTreeState st; AudioFormatManager fm; AudioBuffer<float> smp; double smpRate=44100, sr=44100, lfo=0;
  MidiKeyboardState keys; String path; float bend=0, lastNote=60; Reverb verb;
  struct V { bool on=false; int note=0; float vel=0, glide=60; double pos=0; ADSR a, f; dsp::StateVariableTPTFilter<float> flt; } v[16];
  static AudioProcessorValueTreeState::ParameterLayout layout() {
    AudioProcessorValueTreeState::ParameterLayout l;
    for (auto& k : knobs) l.add(std::make_unique<AudioParameterFloat>(k.id,k.name,NormalisableRange<float>(k.lo,k.hi,0,k.skew),k.def));
    l.add(std::make_unique<AudioParameterChoice>("type","Filter Type",StringArray{"LPF","HPF","BPF"},0));
    l.add(std::make_unique<AudioParameterChoice>("mode","Play Mode",StringArray{"One Shot","Gate","Loop"},1));
    l.add(std::make_unique<AudioParameterBool>("reverse","Reverse",false));
    return l; }
  Proc() : AudioProcessor(BusesProperties().withOutput("Out",AudioChannelSet::stereo(),true)), st(*this,nullptr,"S2K",layout()) { fm.registerBasicFormats(); }
  float p(const char* id) { return *st.getRawParameterValue(id); }
  void load(const File& file) {
    std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(file));
    if (!r || r->lengthInSamples<2 || r->lengthInSamples>50000000) return;
    AudioBuffer<float> b((int)r->numChannels,(int)r->lengthInSamples); r->read(&b,0,b.getNumSamples(),0,true,true);
    const ScopedLock sl(getCallbackLock()); smp=std::move(b); smpRate=r->sampleRate; path=file.getFullPathName(); for (auto& x:v) x.on=false; }
  void edit(int op) {
    const ScopedLock sl(getCallbackLock()); int n=smp.getNumSamples(); if (n<2) return; for (auto& x:v) x.on=false;
    int f=jmin(n,(int)(smpRate*.05));
    if (op==0) { int s=(int)(p("start")*n), e=(int)(p("end")*n); if (e-s<2) return;
      AudioBuffer<float> t(smp.getNumChannels(),e-s); for (int c=0;c<t.getNumChannels();++c) t.copyFrom(c,0,smp,c,s,e-s); smp=std::move(t);
      st.getParameter("start")->setValueNotifyingHost(0); st.getParameter("end")->setValueNotifyingHost(1); }
    if (op==1) { float m=smp.getMagnitude(0,n); if (m>.0001f) smp.applyGain(.98f/m); }
    if (op==2) smp.applyGainRamp(0,f,0,1);
    if (op==3) smp.applyGainRamp(n-f,f,1,0); }
  void prepareToPlay(double s,int bs) override { sr=s; verb.setSampleRate(s);
    for (auto& x:v) { x.on=false; x.a.setSampleRate(s); x.f.setSampleRate(s); x.flt.prepare({s,(uint32)bs,2}); } }
  void releaseResources() override {}
  bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet()==AudioChannelSet::stereo(); }
  void midi(const MidiMessage& m) {
    if (m.isPitchWheel()) bend=(m.getPitchWheelValue()-8192)/4096.0f;
    if (m.isNoteOn()) { int n=m.getNoteNumber(); if (n<p("low")||n>p("high")||smp.getNumSamples()<2) return;
      V* x=&v[0]; for (auto& y:v) if (!y.on) { x=&y; break; }
      x->on=true; x->note=n; x->vel=m.getFloatVelocity(); x->glide=p("porta")>.001f?lastNote:(float)n; lastNote=(float)n;
      x->pos=p("reverse")>.5f ? p("end")*smp.getNumSamples()-1 : p("start")*smp.getNumSamples();
      x->flt.reset(); x->a.reset(); x->f.reset(); x->a.noteOn(); x->f.noteOn(); }
    else if (m.isNoteOff() && (int)p("mode")!=0) for (auto& x:v) if (x.on && x.note==m.getNoteNumber()) { x.a.noteOff(); x.f.noteOff(); }
    else if (m.isAllNotesOff()||m.isAllSoundOff()) for (auto& x:v) x.on=false; }
  void render(AudioBuffer<float>& out,int from,int to) {
    int n=smp.getNumSamples(); if (n<2) return;
    int s=(int)(p("start")*n), e=jmax(s+1,(int)(p("end")*n)), ls=jlimit(s,e-1,(int)(p("ls")*n)), le=jlimit(ls+1,e,(int)(p("le")*n));
    bool rv=p("reverse")>.5f, loop=(int)p("mode")==2; int type=(int)p("type");
    double offs=p("tune")+p("fine")/100+(int)p("coarse")+(int)p("trans")+bend;
    float pan=(p("pan")+1)*MathConstants<float>::pi/4, gl=std::cos(pan), gr=std::sin(pan), vol=p("vol");
    float cut=p("cut"), env=p("fenv"), kf=p("kf")/100, vf=p("vf")/100, res=p("res"), lp=p("lp"), lf=p("lf"), la=p("la");
    float glideStep=(float)(1.0-std::exp(-1.0/(sr*jmax(.001f,p("porta")/4))));
    for (auto& x:v) { x.a.setParameters({p("a1"),p("d1"),p("s1"),p("r1")}); x.f.setParameters({p("a2"),p("d2"),p("s2"),p("r2")});
      x.flt.setType(type==0?dsp::StateVariableTPTFilterType::lowpass:type==1?dsp::StateVariableTPTFilterType::highpass:dsp::StateVariableTPTFilterType::bandpass);
      x.flt.setResonance(res); }
    for (int i=from;i<to;++i) {
      float m=(float)std::sin(lfo); lfo=std::fmod(lfo+MathConstants<double>::twoPi*p("lr")/sr,MathConstants<double>::twoPi);
      for (auto& x:v) { if (!x.on) continue;
        float a=x.a.getNextSample(), fe=x.f.getNextSample(); if (!x.a.isActive()) { x.on=false; continue; }
        x.glide+=(x.note-x.glide)*glideStep;
        int i0=jlimit(0,n-1,(int)x.pos), i1=jmin(n-1,i0+1); float fr=(float)(x.pos-i0);
        float oct=fe*env*.07f + kf*(x.note-60)/12.0f - vf*(1-x.vel)*5 + m*lf;
        x.flt.setCutoffFrequency(jlimit(20.0f,(float)jmin(20000.0,sr*.45),cut*std::pow(2.0f,oct)));
        float g=a*x.vel*vol*(1-la*.5f*(1+m));
        for (int c=0;c<2;++c) { int sc=jmin(c,smp.getNumChannels()-1); float y=smp.getSample(sc,i0)*(1-fr)+smp.getSample(sc,i1)*fr;
          out.addSample(c,i,x.flt.processSample(c,y)*g*(c?gr:gl)*1.414f); }
        double step=std::pow(2.0,(x.glide-60+offs+m*lp)/12.0)*smpRate/sr;
        x.pos+=rv?-step:step;
        if (!rv) { if (loop && x.pos>=le) x.pos=ls+std::fmod(x.pos-ls,(double)(le-ls)); else if (x.pos>=e) x.on=false; }
        else { if (loop && x.pos<=ls) x.pos=le-1; else if (x.pos<=s) x.on=false; } } } }
  void processBlock(AudioBuffer<float>& b,MidiBuffer& mb) override {
    ScopedNoDenormals nd; b.clear(); keys.processNextMidiBuffer(mb,0,b.getNumSamples(),true); int at=0;
    for (const auto md:mb) { int t=jlimit(at,b.getNumSamples(),md.samplePosition); render(b,at,t); at=t; midi(md.getMessage()); }
    render(b,at,b.getNumSamples());
    Reverb::Parameters rp; float w=p("rev")/100; rp.wetLevel=w*.5f; rp.dryLevel=.5f*(1-w*.5f); rp.roomSize=.6f; verb.setParameters(rp);
    verb.processStereo(b.getWritePointer(0),b.getWritePointer(1),b.getNumSamples()); }
  void getStateInformation(MemoryBlock& d) override { auto t=st.copyState(); t.setProperty("sample",path,nullptr); if (auto x=t.createXml()) copyXmlToBinary(*x,d); }
  void setStateInformation(const void* d,int n) override { if (auto x=getXmlFromBinary(d,n)) if (x->hasTagName("S2K")) {
      auto t=ValueTree::fromXml(*x); st.replaceState(t); File f(t["sample"].toString()); if (f.existsAsFile()) load(f); } }
  AudioProcessorEditor* createEditor() override; bool hasEditor() const override { return true; }
  const String getName() const override { return "S2K Sampler"; } bool acceptsMidi() const override { return true; }
  bool producesMidi() const override { return false; } double getTailLengthSeconds() const override { return 3; }
  int getNumPrograms() override { return 1; } int getCurrentProgram() override { return 0; } void setCurrentProgram(int) override {}
  const String getProgramName(int) override { return {}; } void changeProgramName(int,const String&) override {}
};
struct Ed : AudioProcessorEditor, Timer {
  Proc& pr; OwnedArray<Slider> sl; OwnedArray<Label> lb; OwnedArray<AudioProcessorValueTreeState::SliderAttachment> sa;
  TextButton btn[5]; ComboBox type, mode; ToggleButton rev{"Reverse"}; MidiKeyboardComponent kb;
  std::unique_ptr<AudioProcessorValueTreeState::ComboBoxAttachment> ta, ma; std::unique_ptr<AudioProcessorValueTreeState::ButtonAttachment> ra;
  std::unique_ptr<FileChooser> fc;
  Ed(Proc& p) : AudioProcessorEditor(p), pr(p), kb(p.keys,MidiKeyboardComponent::horizontalKeyboard) {
    for (auto& k:knobs) { auto* s=sl.add(new Slider(Slider::RotaryHorizontalVerticalDrag,Slider::TextBoxBelow)); addAndMakeVisible(s);
      sa.add(new AudioProcessorValueTreeState::SliderAttachment(p.st,k.id,*s)); s->setNumDecimalPlacesToDisplay(2);
      auto* l=lb.add(new Label({},k.name)); l->setJustificationType(Justification::centred); addAndMakeVisible(l); }
    const char* names[]={"LOAD","TRIM","NORMALIZE","FADE IN","FADE OUT"};
    for (int i=0;i<5;++i) { btn[i].setButtonText(names[i]); addAndMakeVisible(btn[i]); if (i) btn[i].onClick=[this,i]{ pr.edit(i-1); }; }
    btn[0].onClick=[this]{ fc=std::make_unique<FileChooser>("Sample",File(),"*.wav;*.aif;*.aiff");
      fc->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[this](const FileChooser& c){ if (c.getResult().existsAsFile()) pr.load(c.getResult()); }); };
    type.addItemList({"LPF","HPF","BPF"},1); mode.addItemList({"One Shot","Gate","Loop"},1);
    addAndMakeVisible(type); addAndMakeVisible(mode); addAndMakeVisible(rev); addAndMakeVisible(kb);
    ta=std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment>(p.st,"type",type);
    ma=std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment>(p.st,"mode",mode);
    ra=std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(p.st,"reverse",rev);
    setSize(800,560); startTimerHz(5); }
  void timerCallback() override { repaint(0,0,getWidth(),40); }
  void paint(Graphics& g) override { g.fillAll(Colour(0xff2d3136)); g.setColour(Colour(0xff8ab826)); g.fillRect(8,6,784,30);
    g.setColour(Colours::black); g.drawText("S2K SAMPLER   |   "+(pr.path.isEmpty()?String("EMPTY"):File(pr.path).getFileName()),16,6,760,30,Justification::centredLeft); }
  void resized() override { for (int i=0;i<5;++i) btn[i].setBounds(8+i*90,44,84,28);
    mode.setBounds(470,44,100,28); type.setBounds(578,44,80,28); rev.setBounds(670,44,100,28);
    for (int i=0;i<sl.size();++i) { int x=i%8*100, y=80+i/8*96; lb[i]->setBounds(x,y,100,18); sl[i]->setBounds(x+10,y+18,80,76); }
    kb.setBounds(0,470,800,90); }
};
AudioProcessorEditor* Proc::createEditor() { return new Ed(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Proc(); }
