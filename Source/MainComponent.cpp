#include "MainComponent.h"
#include "Diagnostics.h"

//==============================================================================
// InputMeter
//==============================================================================
void InputMeter::setLevel (float linearLevel)
{
    setLevelDb (juce::Decibels::gainToDecibels (linearLevel, -100.0f));
}

void InputMeter::setLevelDb (float db)
{

    // rychly nabeh, pomalsi dobeh
    levelDb = db > levelDb ? db : juce::jmax (db, levelDb - 1.5f);

    if (db >= peakDb)
    {
        peakDb = db;
        peakHoldFrames = 45;
    }
    else if (--peakHoldFrames <= 0)
    {
        peakDb = juce::jmax (db, peakDb - 1.0f);
    }

    repaint();
}

void InputMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (RafaColours::panelLight);
    g.fillRoundedRectangle (r, 4.0f);

    auto toX = [&r] (float db)
    {
        return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    };

    auto inner = r.reduced (2.0f);
    auto x = toX (levelDb);

    // farebne pasma: zelena do -12 dB, zlta do -3 dB, cervena nad
    auto greenEnd  = toX (-12.0f);
    auto yellowEnd = toX (-3.0f);

    g.setColour (RafaColours::meterLow);
    g.fillRect (juce::Rectangle<float> (inner.getX(), inner.getY(), juce::jmin (x, greenEnd) - inner.getX(), inner.getHeight()));

    if (x > greenEnd)
    {
        g.setColour (RafaColours::meterMid);
        g.fillRect (juce::Rectangle<float> (greenEnd, inner.getY(), juce::jmin (x, yellowEnd) - greenEnd, inner.getHeight()));
    }

    if (x > yellowEnd)
    {
        g.setColour (RafaColours::meterHigh);
        g.fillRect (juce::Rectangle<float> (yellowEnd, inner.getY(), x - yellowEnd, inner.getHeight()));
    }

    if (peakDb > -60.0f)
    {
        g.setColour (RafaColours::text);
        g.fillRect (toX (peakDb) - 1.0f, inner.getY(), 2.0f, inner.getHeight());
    }

    g.setColour (RafaColours::text.withAlpha (0.5f));
    g.setFont (juce::FontOptions (11.0f));

    for (auto mark : { -48.0f, -24.0f, -12.0f, -6.0f, 0.0f })
    {
        auto mx = toX (mark);
        g.drawVerticalLine ((int) mx, r.getBottom() - 5.0f, r.getBottom());
    }
}

//==============================================================================
// MainComponent
//==============================================================================
MainComponent::MainComponent (te::Engine& e)
    : engine (e)
{
    setLookAndFeel (&lookAndFeel);
    engine.getPluginManager().createBuiltInType<LoopBridgePlugin>();

    juce::PropertiesFile::Options opts;
    opts.applicationName     = "RAFA MUSIC STUDIO";
    opts.filenameSuffix      = "settings";
    opts.folderName          = "RAFA MUSIC STUDIO";
    opts.osxLibrarySubFolder = "Application Support";
    settings = std::make_unique<juce::PropertiesFile> (opts);

    // ---- hlavicka
    titleLabel.setText ("RAFA MUSIC STUDIO", juce::dontSendNotification);
    titleLabel.setFont (juce::FontOptions (28.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, RafaColours::accent);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText (sk ("Etapa 1 · skúška zvuku"), juce::dontSendNotification);
    subtitleLabel.setColour (juce::Label::textColourId, RafaColours::textDim);
    subtitleLabel.setFont (juce::FontOptions (14.0f));
    addAndMakeVisible (subtitleLabel);

    songLabel.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    songLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (songLabel);

    newSongButton.setButtonText (sk ("Nová skladba"));
    newSongButton.onClick = [this] { createNewSong(); };
    openSongButton.setButtonText (sk ("Otvoriť skladbu"));
    openSongButton.onClick = [this] { openSong(); };
    folderButton.setButtonText (sk ("Priečinok skladby"));
    folderButton.onClick = [this]
    {
        if (editFile != juce::File())
            editFile.getParentDirectory().startAsProcess();
    };
    exportButton.setButtonText (sk ("Exportovať mix (WAV)"));
    exportButton.onClick = [this] { exportMix(); };
    audioSettingsButton.setButtonText (sk ("Nastavenia zvuku"));
    audioSettingsButton.onClick = [this] { showAudioSettings(); };
    diagnosticsButton.setButtonText (sk ("Diagnostika"));
    diagnosticsButton.onClick = [this] { runDiagnostics(); };

    for (auto* b : { &newSongButton, &openSongButton, &folderButton, &exportButton, &audioSettingsButton, &diagnosticsButton })
        addAndMakeVisible (b);

    // ---- zariadenie
    deviceTitleLabel.setText (sk ("Zvukové zariadenie"), juce::dontSendNotification);
    deviceTitleLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    addAndMakeVisible (deviceTitleLabel);

    deviceInfoLabel.setFont (juce::FontOptions (14.0f));
    deviceInfoLabel.setJustificationType (juce::Justification::topLeft);
    deviceInfoLabel.setColour (juce::Label::textColourId, RafaColours::textDim);
    addAndMakeVisible (deviceInfoLabel);

    inputTitleLabel.setText (sk ("Vstup pre gitaru:"), juce::dontSendNotification);
    inputTitleLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    addAndMakeVisible (inputTitleLabel);

    inputCombo.setTextWhenNoChoicesAvailable (sk ("Žiadny vstup – otvor Nastavenia zvuku"));
    inputCombo.onChange = [this]
    {
        settings->setValue ("inputDeviceID", getSelectedInputID());
        settings->saveIfNeeded();
        attachMeterToSelectedInput();
    };
    addAndMakeVisible (inputCombo);

    monitorToggle.setButtonText (sk ("Počúvať vstup cez počítač"));
    monitorToggle.setTooltip (sk ("Vypni, ak počuješ gitaru priamo z komba – inak bude zvuk zdvojený."));
    monitorToggle.setToggleState (settings->getBoolValue ("monitoring", false), juce::dontSendNotification);
    inputGainDb = (float) juce::jlimit (-24.0, 24.0, settings->getDoubleValue ("inputGainDb", 0.0));
    applyInputGain();
    monitorToggle.onClick = [this]
    {
        settings->setValue ("monitoring", monitorToggle.getToggleState());
        applyMonitoring();
    };
    addAndMakeVisible (monitorToggle);
    addAndMakeVisible (inputMeter);

    // ---- transport
    recordButton.setButtonText (sk ("NAHRÁVAŤ  (R)"));
    recordButton.setColour (juce::TextButton::buttonColourId, RafaColours::record.darker (0.3f));
    recordButton.onClick = [this] { startRecording(); };

    playButton.setButtonText (sk ("PREHRAŤ  (medzerník)"));
    playButton.setColour (juce::TextButton::buttonColourId, RafaColours::play.darker (0.4f));
    playButton.onClick = [this] { togglePlay(); };

    stopButton.setButtonText ("STOP");
    stopButton.onClick = [this] { stopTransport(); };

    rewindButton.setButtonText (sk ("Na začiatok"));
    rewindButton.onClick = [this] { rewind(); };

    for (auto* b : { &recordButton, &playButton, &stopButton, &rewindButton })
        addAndMakeVisible (b);

    timeLabel.setFont (juce::FontOptions (30.0f, juce::Font::bold));
    timeLabel.setJustificationType (juce::Justification::centred);
    timeLabel.setColour (juce::Label::textColourId, RafaColours::text);
    addAndMakeVisible (timeLabel);

    statusLabel.setFont (juce::FontOptions (14.0f));
    addAndMakeVisible (statusLabel);

    // ---- stopy
    trackList.onDeleteTrack = [this] (te::AudioTrack& t) { deleteTrack (t); };
    trackViewport.setViewedComponent (&trackList, false);
    trackViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (trackViewport);

    // ---- motor
    juce::Logger::writeToLog ("2a. obrazovka vytvorena, pripajam zariadenia");
    auto& dm = engine.getDeviceManager();
    dm.addChangeListener (this);
    dm.deviceManager.addAudioCallback (&audioWatch);
    if (settings->containsKey ("recordOffsetMs"))
        setRecordOffsetMs (settings->getDoubleValue ("recordOffsetMs", 0.0));
    rememberOrRestorePreferredInput (false);
    ensureMonoInputs();
    refreshInputList();
    attachMeterToSelectedInput();
    updateDeviceInfo();

    juce::Logger::writeToLog ("2b. zariadenia: " + dm.deviceManager.getCurrentAudioDeviceType()
                              + " / " + (dm.deviceManager.getCurrentAudioDevice() != nullptr
                                            ? dm.deviceManager.getCurrentAudioDevice()->getName() : juce::String ("ziadne")));

    auto last = juce::File (settings->getValue ("lastSong"));
    juce::Logger::writeToLog ("2c. otvaram skladbu: " + last.getFullPathName());

    if (last.existsAsFile())
        loadEdit (last);
    else
        createNewSong();

    setWantsKeyboardFocus (true);
    setSize (1180, 790);
    startTimerHz (30);

    setStatus (sk ("Pripravené. Vyber vstup pre gitaru a stlač NAHRÁVAŤ."));

    juce::Logger::writeToLog ("2d. skladba otvorena, spustam HTML obrazovku");
    setupWebUI();
    juce::Logger::writeToLog ("2e. HTML obrazovka: " + juce::String (webUIActive ? "aktivna" : "klasicka obrazovka"));
}

MainComponent::~MainComponent()
{
    stopTimer();
    webView = nullptr;
    engine.getDeviceManager().deviceManager.removeAudioCallback (&audioWatch);
    engine.getDeviceManager().removeChangeListener (this);
    detachMeter();
    detachOutputMeter();
    closeEdit();
    setLookAndFeel (nullptr);
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (RafaColours::background);

    auto r = getLocalBounds();
    auto header = r.removeFromTop (136);

    g.setColour (RafaColours::panel);
    g.fillRect (header);

    auto devicePanel = r.removeFromTop (150).reduced (16, 10);
    g.setColour (RafaColours::panel);
    g.fillRoundedRectangle (devicePanel.toFloat(), 10.0f);

    auto transportPanel = r.removeFromTop (90).reduced (16, 6);
    g.setColour (RafaColours::panel);
    g.fillRoundedRectangle (transportPanel.toFloat(), 10.0f);
}

void MainComponent::resized()
{
    if (webView != nullptr)
        webView->setBounds (getLocalBounds());

    auto r = getLocalBounds();

    // ---- hlavicka
    auto header = r.removeFromTop (136).reduced (20, 10);
    auto top = header.removeFromTop (44);
    titleLabel.setBounds (top.removeFromLeft (360));
    songLabel.setBounds (top);
    subtitleLabel.setBounds (header.removeFromTop (18).withWidth (400));
    header.removeFromTop (10);

    auto buttons = header.removeFromTop (36);
    auto bw = 160;
    for (auto* b : { &newSongButton, &openSongButton, &folderButton, &exportButton })
    {
        b->setBounds (buttons.removeFromLeft (bw).reduced (3, 0));
    }
    diagnosticsButton.setBounds (buttons.removeFromRight (130).reduced (3, 0));
    audioSettingsButton.setBounds (buttons.removeFromRight (170).reduced (3, 0));

    // ---- zariadenie
    auto device = r.removeFromTop (150).reduced (16, 10).reduced (16, 10);
    auto left = device.removeFromLeft (device.getWidth() / 2);
    deviceTitleLabel.setBounds (left.removeFromTop (22));
    deviceInfoLabel.setBounds (left);

    auto right = device;
    inputTitleLabel.setBounds (right.removeFromTop (22));
    right.removeFromTop (4);
    inputCombo.setBounds (right.removeFromTop (30));
    right.removeFromTop (8);
    inputMeter.setBounds (right.removeFromTop (18));
    right.removeFromTop (6);
    monitorToggle.setBounds (right.removeFromTop (26));

    // ---- transport
    auto transport = r.removeFromTop (90).reduced (16, 6).reduced (12, 12);
    recordButton.setBounds (transport.removeFromLeft (190).reduced (4, 0));
    playButton.setBounds (transport.removeFromLeft (220).reduced (4, 0));
    stopButton.setBounds (transport.removeFromLeft (110).reduced (4, 0));
    rewindButton.setBounds (transport.removeFromLeft (130).reduced (4, 0));
    timeLabel.setBounds (transport.removeFromLeft (170));
    statusLabel.setBounds (transport.reduced (8, 0));

    // ---- stopy
    trackViewport.setBounds (r.reduced (16, 10));
    trackList.setSize (trackViewport.getMaximumVisibleWidth(), trackList.getIdealHeight());
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::spaceKey)
    {
        togglePlay();
        return true;
    }

    if (key.getTextCharacter() == 'r' || key.getTextCharacter() == 'R')
    {
        startRecording();
        return true;
    }

    if (key == juce::KeyPress::homeKey)
    {
        rewind();
        return true;
    }

    return false;
}

void MainComponent::setStatus (const juce::String& text, juce::Colour colour)
{
    if (colour == RafaColours::play)        statusLevel = "ok";
    else if (colour == RafaColours::accent) statusLevel = "warn";
    else if (colour == RafaColours::record) statusLevel = text.startsWith (sk ("●")) ? "recording" : "error";
    else                                    statusLevel = "info";

    statusLabel.setText (text, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, colour);
}

//==============================================================================
// Skladby
//==============================================================================
void MainComponent::createNewSong()
{
    cleanupEmptyDraft();

    // nepomenovana skladba: vlastny jednoznacny priecinok v Rozpracované
    auto name = sk ("Bez názvu ") + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    auto folder = RafaPaths::getDraftsFolder().getNonexistentChildFile (name, {}, false);
    folder.createDirectory();

    loadEdit (folder.getChildFile (folder.getFileName() + ".tracktionedit"));
    setStatus (sk ("Nová skladba. Pomenuješ ju cez PROJECT › Uložiť ako…"));
}

void MainComponent::openSong()
{
    auto chooser = std::make_shared<juce::FileChooser> (sk ("Otvoriť skladbu"),
                                                        RafaPaths::getSongsFolder(), "*.tracktionedit");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();

                              if (f.existsAsFile())
                              {
                                  loadEdit (f);
                                  setStatus (sk ("Skladba otvorená."));
                              }
                          });
}

void MainComponent::closeEdit()
{
    if (edit == nullptr)
        return;

    cancelFlyingLayer();
    edit->getTransport().stop (false, false);
    removeLoopBridge();
    saveEdit();
    clearHistory();
    detachAllTrackMeters();
    edit->getTransport().removeChangeListener (this);
    trackList.setEdit (nullptr);
    currentRecordingTrack = nullptr;
    editFileOps = nullptr;          // pred zrusenim skladby
    editFileOpsFor = nullptr;
    edit = nullptr;
}

void MainComponent::loadEdit (const juce::File& file)
{
    closeEdit();

    editFile = file;
    editFile.getParentDirectory().createDirectory();

    if (editFile.existsAsFile())
        edit = te::loadEditFromFile (engine, editFile);
    else
        edit = te::createEmptyEdit (engine, editFile);

    if (edit == nullptr)
    {
        setStatus (sk ("Skladbu sa nepodarilo otvoriť."), RafaColours::record);
        return;
    }

    edit->playInStopEnabled = true;
    edit->getTransport().addChangeListener (this);
    edit->getTransport().ensureContextAllocated();

    // predvolene anglicke mena stop prelozime
    for (auto* t : te::getAudioTracks (*edit))
        if (t->getName().startsWith ("Track "))
            t->setName (sk ("Stopa ") + t->getName().fromFirstOccurrenceOf ("Track ", false, false));

    initTempoDefaults();
    applyMonitoring();
    selectedTrackId = edit->state.getProperty ("rafaSelectedTrack").toString();
    trackList.setEdit (edit.get());
    resized();

    songLabel.setText (songDisplayName(), juce::dontSendNotification);
    settings->setValue ("lastSong", editFile.getFullPathName());
    settings->saveIfNeeded();

    saveEdit();
    updateTransportButtons();
}

void MainComponent::saveEdit (bool automatic)
{
    saveDueMs = 0;
    if (edit == nullptr)
        return;

    if (bridgePlugin != nullptr)   // pomocny plugin premostenia sa do projektu neuklada
    {
        auto* bp = dynamic_cast<LoopBridgePlugin*> (bridgePlugin.get());
        const bool busy = bp != nullptr && (bp->getResult() == LoopBridgePlugin::Result::waiting
                                             || bp->getResult() == LoopBridgePlugin::Result::playing);

        if (busy)
        {
            // premostenie prave hra: ulozenie pockame (najviac ~1 s), aby nevznikla medzera
            saveDueMs = juce::Time::getMillisecondCounter() + 250;
            return;
        }

        removeLoopBridge();   // pomocny plugin sa do projektu neuklada
    }

    if (editFileOps == nullptr || editFileOpsFor != edit.get())
    {
        editFileOps = std::make_unique<te::EditFileOperations> (*edit);
        editFileOpsFor = edit.get();
    }

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    editFileOps->save (false, true, false);
    RAFA_T ("save " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms");
}

//==============================================================================
// Zariadenia a vstupy
//==============================================================================
void MainComponent::ensureMonoInputs()
{
    // Gitaru nahravame mono: kazdy vstupny kanal zariadenia bude samostatny vstup.
    auto& dm = engine.getDeviceManager();
    bool needsChange = false;

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* w = dm.getWaveInDevice (i))
            if (w->getChannels().getNumChannels() != 1)
                needsChange = true;

    if (needsChange)
        dm.setAllWaveInputsToNumChannels (1);

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* w = dm.getWaveInDevice (i))
            if (! w->isEnabled())
                dm.setDeviceEnabled (*w, true);
}

void MainComponent::refreshInputList()
{
    auto& dm = engine.getDeviceManager();
    auto previous = getSelectedInputID();

    if (previous.isEmpty())
        previous = settings->getValue ("inputDeviceID");

    inputCombo.clear (juce::dontSendNotification);
    inputDeviceIDs.clear();

    juce::String deviceName;

    // meno vstupneho zariadenia (pri Windows Audio je getName() meno vystupu, napr. reproduktorov)
    if (auto* dev = dm.deviceManager.getCurrentAudioDevice())
    {
        deviceName = dm.deviceManager.getAudioDeviceSetup().inputDeviceName;

        if (deviceName.isEmpty())
            deviceName = dev->getName();
    }

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
    {
        if (auto* w = dm.getWaveInDevice (i))
        {
            inputDeviceIDs.add (w->getDeviceID());
            inputCombo.addItem (w->getName() + (deviceName.isNotEmpty() ? "   (" + deviceName + ")" : juce::String()),
                                inputDeviceIDs.size());
        }
    }

    auto index = inputDeviceIDs.indexOf (previous);
    inputCombo.setSelectedId (index >= 0 ? index + 1 : (inputDeviceIDs.isEmpty() ? 0 : 1),
                              juce::dontSendNotification);
}

juce::String MainComponent::getSelectedInputID() const
{
    auto id = inputCombo.getSelectedId();
    return id > 0 ? inputDeviceIDs[id - 1] : juce::String();
}

void MainComponent::detachMeter()
{
    // Zariadenie mohlo medzitym zaniknut (napr. odpojene kombo) - odhlasime sa len z existujuceho
    if (meteredDevice != nullptr)
    {
        auto& dm = engine.getDeviceManager();

        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (dm.getWaveInDevice (i) == meteredDevice)
                meteredDevice->levelMeasurer.removeClient (meterClient);
    }

    meteredDevice = nullptr;
    meterClient.reset();
    audioWatch.meterInput.store (-1);
}

void MainComponent::attachMeterToSelectedInput()
{
    detachMeter();

    auto id = getSelectedInputID();
    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
    {
        if (auto* w = dm.getWaveInDevice (i); w != nullptr && w->getDeviceID() == id)
        {
            meteredDevice = w;
            meteredDevice->levelMeasurer.addClient (meterClient);

            // ten isty vstup merame aj priamo (bez ohladu na MONITOR): prvy kanal vstupu
            // -> poradie medzi aktivnymi vstupnymi kanalmi zvukoveho zariadenia
            int idx = -1;
            if (auto* dev = dm.deviceManager.getCurrentAudioDevice(); dev != nullptr && w->getChannels().size() > 0)
            {
                const int devCh = w->getChannels()[0].indexInDevice;
                const auto active = dev->getActiveInputChannels();
                if (devCh >= 0 && active[devCh])
                {
                    idx = 0;
                    for (int c = 0; c < devCh; ++c)
                        if (active[c]) ++idx;
                }
            }
            audioWatch.meterInput.store (idx);
            RAFA_T ("meter vstup " + w->getName() + " kanal v zariadeni " + juce::String (w->getChannels().size() > 0 ? w->getChannels()[0].indexInDevice : -1)
                    + " -> poradie " + juce::String (idx));
            break;
        }
    }
}

void MainComponent::applyMonitoring()
{
    auto mode = monitorToggle.getToggleState() ? te::InputDevice::MonitorMode::on
                                               : te::InputDevice::MonitorMode::off;

    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* w = dm.getWaveInDevice (i))
            w->setMonitorMode (mode);
}

void MainComponent::updateDeviceInfo()
{
    auto& dm  = engine.getDeviceManager();
    auto& adm = dm.deviceManager;

    juce::String info;

    if (auto* dev = adm.getCurrentAudioDevice())
    {
        auto sr = dev->getCurrentSampleRate();
        auto msOf = [sr] (int samples) { return sr > 0 ? juce::String ((double) samples * 1000.0 / sr, 1) : juce::String ("?"); };

        auto setup = adm.getAudioDeviceSetup();
        auto inName  = setup.inputDeviceName.isNotEmpty()  ? setup.inputDeviceName  : dev->getName();
        auto outName = setup.outputDeviceName.isNotEmpty() ? setup.outputDeviceName : dev->getName();

        auto totalMs = msOf (dev->getInputLatencyInSamples() + dev->getOutputLatencyInSamples()
                             + dev->getCurrentBufferSizeSamples());

        info << sk ("Ovládač: ") << adm.getCurrentAudioDeviceType() << "\n"
             << sk ("Vstup: ") << inName << "\n"
             << sk ("Výstup: ") << outName << "\n"
             << juce::String (sr / 1000.0, 1) << " kHz  ·  buffer " << dev->getCurrentBufferSizeSamples()
             << sk (" vzoriek  ·  odhad oneskorenia ") << totalMs << " ms"
             << "  ·  CPU " << juce::String (dm.getCpuUsage() * 100.0f, 0) << " %";
    }
    else
    {
        info << sk ("Žiadne zvukové zariadenie nie je otvorené.\nKlikni na „Nastavenia zvuku“ a vyber zariadenie.");
    }

    deviceInfoLabel.setText (info, juce::dontSendNotification);
}

void MainComponent::showAudioSettings()
{
    auto* selector = new juce::AudioDeviceSelectorComponent (engine.getDeviceManager().deviceManager,
                                                             0, 64,      // vstupy
                                                             0, 64,      // vystupy
                                                             false,      // MIDI vstupy (Etapa 3)
                                                             false,      // MIDI vystupy
                                                             false,      // kanaly samostatne, nie v paroch
                                                             false);
    selector->setSize (560, 520);

    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = sk ("Nastavenia zvuku");
    o.dialogBackgroundColour = RafaColours::panel;
    o.content.setOwned (selector);
    o.resizable = true;
    o.useNativeTitleBar = true;
    o.launchAsync();
}

void MainComponent::runDiagnostics()
{
    // Skenovanie zariadeni moze narusit zvuk - len ked je vsetko zastavene
    if (edit != nullptr && (edit->getTransport().isPlaying() || recNow()))
    {
        setStatus (sk ("Diagnostiku spusti, keď je prehrávanie zastavené."), RafaColours::accent);
        return;
    }

    auto report = Diagnostics::buildReport (engine, edit.get(), editFile);
    {
        const char* nl = "\r\n";
        report << nl << "--- Vypadky zvuku (od spustenia / vynulovania) ---" << nl
               << "Pocet: " << dropouts << ", max. vytazenie CPU zvukom: " << juce::roundToInt (cpuPeak * 100.0f) << " %"
               << ", najdlhsia medzera medzi blokmi: " << juce::String (audioWatch.worstGapMs.load(), 1) << " ms" << nl
               << "Rucny posun nahravok: " << juce::String (getRecordOffsetMs(), 1) << " ms, automaticka kompenzacia motora: "
               << juce::String (engine.getDeviceManager().getRecordAdjustmentMs(), 1) << " ms" << nl;

        for (auto& l : dropoutLog)
            report << "  " << l << nl;

        report << "Plynule prve opakovanie slucky: " << (smoothLoopEnabled() ? "ZAP" : "VYP")
               << (lastBridgeReport.isNotEmpty() ? " (posledne: " + lastBridgeReport + ")" : juce::String()) << nl;

        // poslednych 40 udalosti (REC/STOP/vrstvy) - pomoze pri hladani chyby
        juce::StringArray ev;
        ev.addLines (RafaPaths::getRootFolder().getChildFile ("udalosti.txt").loadFileAsString());
        ev.removeEmptyStrings();
        report << nl << "--- Posledne udalosti ---" << nl;
        for (int i = juce::jmax (0, ev.size() - 40); i < ev.size(); ++i)
            report << "  " << ev[i] << nl;
    }
    auto file = Diagnostics::saveReport (report);
    juce::SystemClipboard::copyTextToClipboard (report);

    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
        sk ("Diagnostika"),
        sk ("Správa je skopírovaná do schránky – stačí ju vložiť do chatu (Ctrl+V).\n\nUložená je aj tu:\n")
            + file.getFullPathName());
}

void MainComponent::exportMix()
{
    if (edit == nullptr)
        return;

    if (te::getAudioTracks (*edit).isEmpty() || edit->getLength().inSeconds() <= 0.0)
    {
        setStatus (sk ("Nie je čo exportovať – najprv niečo nahraj."), RafaColours::accent);
        return;
    }

    stopTransport();
    saveEdit();

    auto exportFolder = editFile.getParentDirectory().getChildFile ("Export");
    exportFolder.createDirectory();
    auto out = exportFolder.getNonexistentChildFile (editFile.getFileNameWithoutExtension() + " - mix", ".wav", false);

    setStatus (sk ("Exportujem…"));

    if (te::Renderer::renderToFile (*edit, out, false))
    {
        setStatus (sk ("Mix uložený: ") + out.getFileName(), RafaColours::play);
        out.revealToUser();
    }
    else
    {
        setStatus (sk ("Export sa nepodaril."), RafaColours::record);
    }
}

//==============================================================================
// Transport
//==============================================================================
te::AudioTrack* MainComponent::prepareTrackForRecording()
{
    auto inputID = getSelectedInputID();

    if (inputID.isEmpty())
    {
        setStatus (sk ("Najprv vyber vstup pre gitaru."), RafaColours::accent);
        return nullptr;
    }

    // Pouzijeme vybranu prazdnu vrstvu, inak poslednu prazdnu, inak pridame novu
    auto tracks = te::getAudioTracks (*edit);
    te::AudioTrack* target = nullptr;

    if (auto* sel = findTrackById (getSelectedTrackId()); sel != nullptr && sel->getClips().isEmpty())
        target = sel;

    if (target == nullptr && ! tracks.isEmpty() && tracks.getLast()->getClips().isEmpty())
        target = tracks.getLast();

    recordTrackWasCreated = false;

    if (target == nullptr)
    {
        edit->ensureNumberOfAudioTracks (tracks.size() + 1);
        target = te::getAudioTracks (*edit).getLast();
        recordTrackWasCreated = true;
    }

    if (target == nullptr)
        return nullptr;

    // predvolene meno prepiseme, vlastne meno od pouzivatela nechame
    if (target->getName().isEmpty() || target->getName().startsWith (sk ("Stopa ")) || target->getName().startsWith ("Track "))
        target->setName (sk ("Gitara ") + juce::String (te::getAudioTracks (*edit).indexOf (target) + 1));

    selectTrack (target->itemID.toString());

    edit->getTransport().ensureContextAllocated();

    bool assigned = false;
    juce::String assignError;

    for (auto* instance : edit->getAllInputDevices())
    {
        if (instance->getInputDevice().getDeviceType() != te::InputDevice::waveDevice)
            continue;

        // vsetko ostatne odzbrojime
        for (auto id : instance->getTargets())
            instance->setRecordingEnabled (id, false);

        if (instance->getInputDevice().getDeviceID() == inputID)
        {
            auto result = instance->setTarget (target->itemID, true, &edit->getUndoManager(), 0);

            if (! result.has_value())
            {
                assignError = result.error();
                continue;
            }

            instance->setRecordingEnabled (target->itemID, true);

            // overime, ze vstup je naozaj nasmerovany do tejto stopy a pripraveny nahravat
            if (instance->getTargets().contains (target->itemID)
                 && instance->isRecordingEnabled (target->itemID))
                assigned = true;
            else
                assignError = sk ("vstup sa nepodarilo zapnúť na nahrávanie");
        }
    }

    if (! assigned)
    {
        if (assignError.isEmpty())
            assignError = sk ("vybraný vstup sa nenašiel – skontroluj Nastavenia zvuku");

        setStatus (sk ("Nahrávanie sa nespustilo: ") + assignError, RafaColours::record);
        logEvent ("CHYBA vstupu: " + assignError);
        return nullptr;
    }

    return target;
}

void MainComponent::startRecording()
{
    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();

    // predosle nahravanie sa este overuje (napr. STOP tesne predtym) - dokoncime to hned,
    // aby REC pri hrajucej slucke spravne zvolil vrstvu bez zastavenia
    if (pendingRecordingCheck && ! transport.isRecording() && ! transport.isRecordingStopping())
        checkFinishedRecording();

    // Tempo z gitary: REC pocas pocuvania uderov = nahrat hned s doterajsim tempom
    if (guitarTap.active)
    {
        guitarTap.active = false;
        audioWatch.stopOnsets();
        logEvent ("tempo z gitary: preskocene, nahravam s tempom " + juce::String (edit->tempoSequence.getTempo (0)->getBpm(), 1));
        guitarTap.bypassOnce = true;
    }

    // prva nahravka skladby: tempo podla 4 uderov do strun (nastavenie)
    if (guitarTempoEnabled() && ! guitarTap.bypassOnce && ! transport.isPlaying() && ! fly.active
         && ! pendingRecordingCheck && ! songHasRecordings())
    {
        guitarTap = {};
        guitarTap.active = true;
        guitarTap.startMs = juce::Time::getMillisecondCounter();
        audioWatch.startOnsets();
        logEvent ("tempo z gitary: cakam na 4 udery");
        setStatus (sk ("Udri 4× do strún svojím tempom (napr. tlmené struny)… REC = preskočiť, STOP = zrušiť."), RafaColours::record);
        updateTransportButtons();
        return;
    }
    guitarTap.bypassOnce = false;

    // predosla nahravka sa este dopisuje / spracuva - nove REC by prepisalo jej evidenciu (historia, UNDO)
    if (! transport.isRecording() && ! fly.active && (pendingRecordingCheck || transport.isRecordingStopping()))
    {
        logEvent ("REC odlozene: predosla nahravka sa este dokoncuje");
        setStatus (sk ("Dokončujem predchádzajúcu nahrávku – stlač REC o chvíľu znova."), RafaColours::accent);
        return;
    }

    logEvent ("REC stlacene: hra=" + juce::String ((int) transport.isPlaying()) + " nahrava=" + juce::String ((int) transport.isRecording())
              + " slucka=" + juce::String ((int) transport.looping) + " vrstva=" + juce::String ((int) fly.active)
              + " caka_na_kontrolu=" + juce::String ((int) pendingRecordingCheck));

    if (fly.active)   // REC pocas vrstvy: este nezacala = zrusit, inak dokoncit na konci prechodu
    {
        if (fly.started)
        {
            logEvent ("-> dokoncenie vrstvy na konci prechodu");
            finishFlyingAtPassEnd();
        }
        else
        {
            logEvent ("-> zrusenie cakajucej vrstvy");
            cancelFlyingLayer();
        }
        return;
    }

    // slucka uz hra a nic sa nenahrava: dalsia vrstva bez zastavenia (od najblizsieho LOOP IN)
    if (! transport.isRecording() && transport.looping && transport.isPlaying() && ! pendingRecordingCheck
         && transport.getLoopRange().getLength().inSeconds() >= 2.0)
    {
        if (startFlyingLayer())
        {
            logEvent ("-> vrstva bez zastavenia");
            return;
        }
    }

    if (transport.isRecording())
    {
        // v slucke REC ukonci vrstvu a slucka hra dalej; inak REC = STOP
        logEvent (loopRecordPass ? "-> ukoncenie vrstvy, slucka hra dalej" : "-> STOP nahravania");
        if (loopRecordPass)
            finishLoopRecordingPass();
        else
            stopTransport();

        return;
    }

    logEvent ("-> nove nahravanie od zaciatku (s odpocitanim podla nastavenia)");

    if (transport.looping && transport.getLoopRange().getLength().inSeconds() < 2.0)
    {
        setStatus (sk ("Slučka je príliš krátka na nahrávanie (minimum 2 s). Predĺž ju."), RafaColours::accent);
        return;
    }

    if (transport.isPlaying())
        transport.stop (false, false);

    currentRecordingTrack = prepareTrackForRecording();

    if (currentRecordingTrack == nullptr)
        return;

    recordingTrackID = currentRecordingTrack->itemID;
    clipsBeforeRecording = currentRecordingTrack->getClips().size();
    pendingRecordingCheck = false;
    recordingStartedMs = juce::Time::getMillisecondCounter();
    stoppedBeforeLoopEnd = false;

    trackList.refreshIfChanged();
    trackList.setRecordingTrack (currentRecordingTrack);

    if (transport.looping)
    {
        // Slucka: nahra sa presne jeden prechod od LOOP IN po LOOP OUT, potom slucka hra dalej
        loopRecordPass = true;
        loopWrapped = false;
        lastLoopPosition = -1.0e9;
        installLoopBridge (*currentRecordingTrack);
        transport.setPosition (transport.getLoopRange().getStart());
        recordStartSec = transport.getLoopRange().getStart().inSeconds();
        transport.record (false);
        setStatus (sk ("● Nahrávam vrstvu slučky do stopy „") + currentRecordingTrack->getName()
                     + sk ("“ – jeden prechod, potom hrá ďalej."), RafaColours::record);
    }
    else
    {
        // Rezim vrstvenia: kazda nova vrstva zacina od zaciatku skladby (pozicia 0),
        // aby sedela s predchadzajucimi. Nahravanie z aktualnej pozicie zatial nie je.
        transport.setPosition (te::TimePosition());
        recordStartSec = 0.0;
        transport.record (false);
        setStatus (sk ("● Nahrávam od začiatku do stopy „") + currentRecordingTrack->getName() + sk ("“ – STOP ukončí nahrávanie."),
                   RafaColours::record);
    }
    updateTransportButtons();
}

void MainComponent::togglePlay()
{
    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();

    if (transport.isPlaying() || transport.isRecording())
        stopTransport();
    else
    {
        if (transport.looping)
        {
            auto range = transport.getLoopRange();
            auto pos = transport.getPosition();

            if (pos < range.getStart() || pos >= range.getEnd())
                transport.setPosition (range.getStart());
        }

        transport.play (false);
        setStatus (transport.looping ? sk ("Prehrávam slučku…") : sk ("Prehrávam…"), RafaColours::play);
    }

    updateTransportButtons();
}

void MainComponent::stopTransport()
{
    if (edit == nullptr)
        return;

    if (guitarTap.active)
    {
        guitarTap.active = false;
        audioWatch.stopOnsets();
        logEvent ("tempo z gitary: zrusene (STOP)");
        setStatus (sk ("Zrušené."), RafaColours::accent);
        updateTransportButtons();
        return;
    }

    auto& transport = edit->getTransport();
    stopFlyingNow();
    const bool wasRecording = transport.isRecording();
    stoppedBeforeLoopEnd = wasRecording && loopRecordPass;   // STOP este v prvom prechode slucky
    loopRecordPass = false;

    // zastavene este pocas odpocitania? Presne podla polohy prehravania (odpocitanie bezi pred
    // zaciatkom nahravania), nie podla odhadu casu.
    const double stopPosSec = edit->getTransport().getPosition().inSeconds();
    stoppedDuringCountIn = wasRecording && stopPosSec < recordStartSec - 0.0005;
    logEvent ("STOP: nahravalo=" + juce::String ((int) wasRecording) + " pocas_odpocitania=" + juce::String ((int) stoppedDuringCountIn)
              + (wasRecording ? " poloha=" + juce::String (stopPosSec - recordStartSec, 3) + " s" : juce::String()));

    transport.stop (false, false);

    if (wasRecording)
    {
        // klip vznika az po ukonceni nahravania - overime ho v casovaci
        pendingRecordingCheck = true;
        recordingCheckDeadline = juce::Time::getMillisecondCounter() + 4000;
        setStatus (sk ("Ukladám nahrávku…"));
    }
    else
    {
        setStatus (sk ("Zastavené."));
    }

    trackList.setRecordingTrack (nullptr);
    currentRecordingTrack = nullptr;
    updateTransportButtons();
}

void MainComponent::rewind()
{
    if (edit == nullptr || recNow())
        return;

    auto& tr = edit->getTransport();
    tr.setPosition (tr.looping ? tr.getLoopRange().getStart() : te::TimePosition());
}

void MainComponent::checkFinishedRecording()
{
    if (edit == nullptr)
    {
        pendingRecordingCheck = false;
        return;
    }

    auto& transport = edit->getTransport();

    if (transport.isRecording() || transport.isRecordingStopping())
        return;

    te::AudioTrack* track = nullptr;

    for (auto* t : te::getAudioTracks (*edit))
        if (t->itemID == recordingTrackID)
            track = t;

    te::WaveAudioClip* newClip = nullptr;

    if (track != nullptr && track->getClips().size() > clipsBeforeRecording)
        newClip = dynamic_cast<te::WaveAudioClip*> (track->getClips().getLast());

    // STOP este pocas odpocitania: nic sa nenahralo - prazdny klip (dlzka 0) aj novu prazdnu stopu odstranime
    if (stoppedDuringCountIn && newClip != nullptr
         && newClip->getPosition().getEnd().inSeconds() > recordStartSec + 0.001)
        stoppedDuringCountIn = false;   // nieco sa uz nahralo - normalne spracovanie s historiou a UNDO

    if (stoppedDuringCountIn)
    {
        if (newClip != nullptr)
            newClip->removeFromParent();   // cely v odpocitani = bez zvuku z nahravania

        pendingRecordingCheck = false;
        stoppedDuringCountIn = false;

        // klip, ktory konci az po zaciatku nahravania, moze obsahovat zvuk - ten sa spracuje normalne
        // prazdnu stopu nechavame - dalsie nahravanie ju pouzije (mazanie stopy pocas hrania
        // tesne pred vrstvou bez zastavenia sposobovalo pad motora)

        recordTrackWasCreated = false;
        trackList.refreshIfChanged();
        saveEdit (true);
        setStatus (sk ("Nahrávanie zrušené počas odpočítania – nič sa nenahralo."));
        logEvent ("REC zrusene pocas odpocitania");
        return;
    }

    if (newClip != nullptr)
    {
        // Odpocitanie (count-in) sa nahrava tiez - klip orezeme na zaciatok
        // skladby / slucky a v slucke aj na jej koniec (zvuk ostava na mieste).
        {
            auto& tr = edit->getTransport();
            auto loopRange = tr.getLoopRange();
            auto minStart = tr.looping ? loopRange.getStart() : te::TimePosition();

            if (newClip->getPosition().getStart() < minStart)
                newClip->setStart (minStart, true, false);

            if (tr.looping && newClip->getPosition().getEnd() > loopRange.getEnd())
                newClip->setEnd (loopRange.getEnd(), true);
        }

        // nahravanie v slucke: rozdelene "takes" spojit do jedneho celeho prechodu slucky
        RAFA_T ("clipFound pos=" + juce::String (edit->getTransport().getPosition().inSeconds(), 3));
        LoopFlattenResult flat;
        if (newClip->hasAnyTakes())
            flat = flattenLoopTakes (*newClip);
        RAFA_T ("flattenDone pos=" + juce::String (edit->getTransport().getPosition().inSeconds(), 3) + " status=" + juce::String ((int) flat.status));

        auto file = newClip->getOriginalFile();
        auto seconds = newClip->getPosition().getLength().inSeconds();

        if (file.existsAsFile() && file.getSize() > 0 && seconds > 0.0)
        {
            pendingRecordingCheck = false;

            HistoryEntry h;
            h.type = HistoryEntry::take;
            h.label = sk ("pokus v stope „") + track->getName() + sk ("“");
            h.trackId = track->itemID.toString();
            h.clipState = newClip->state.createCopy();
            h.trackCreatedByTake = recordTrackWasCreated;
            const bool unrolled = pendingUnroll.active;
            const int unrollPasses = unrolled ? juce::roundToInt ((pendingUnroll.loopEndAfter - pendingUnroll.loopStart)
                                                                   / juce::jmax (0.001, pendingUnroll.loopEndBefore - pendingUnroll.loopStart)) : 0;
            h.unroll = std::move (pendingUnroll);
            pendingUnroll = {};
            pushHistory (std::move (h));

            saveEdit (true);
            logEvent ("nahravka ulozena: stopa=" + track->getName() + " dlzka=" + juce::String (seconds, 3) + " s"
                      + (flat.status == LoopFlattenResult::failed ? " CHYBA slucky: " + flat.error : juce::String()));
            if (flat.status == LoopFlattenResult::failed && stoppedBeforeLoopEnd)
                setStatus (sk ("Nahrávanie zastavené pred koncom slučky – nahraté ") + juce::String (seconds, 1)
                             + sk (" s. Ak ho nechceš, daj UNDO."), RafaColours::accent);
            else if (flat.status == LoopFlattenResult::failed)
                setStatus (sk ("CHYBA: slučku sa nepodarilo spracovať (") + flat.error
                             + sk ("). Pôvodná nahrávka ostala v priečinku skladby – vrstvu skontroluj alebo vráť (UNDO) a pošli Diagnostiku."),
                           RafaColours::record);
            else if (unrolled)
                setStatus (sk ("Dlhá vrstva uložená (") + juce::String (seconds, 1) + sk (" s) – slučka je teraz ")
                             + juce::String (unrollPasses) + sk ("× dlhšia, ostatné stopy sa opakujú. Ak ju nechceš, daj UNDO."),
                           RafaColours::play);
            else if (transport.looping && transport.isPlaying())
                setStatus (sk ("Vrstva uložená (") + juce::String (seconds, 1)
                             + sk (" s) – slučka hrá ďalej. REC = ďalšia vrstva."), RafaColours::play);
            else
                setStatus (sk ("Nahrávka uložená (") + juce::String (seconds, 1)
                             + sk (" s). Stlač PREHRAŤ alebo nahraj ďalšiu vrstvu."), RafaColours::play);
            return;
        }
    }

    if (juce::Time::getMillisecondCounter() > recordingCheckDeadline)
    {
        pendingRecordingCheck = false;
        saveEdit (true);
        setStatus (sk ("Nahrávka nevznikla alebo je prázdna. Skontroluj vstup a pošli Diagnostiku."),
                   RafaColours::record);
        logEvent ("CHYBA: nahravka nevznikla");
    }
}

void MainComponent::deleteTrack (te::AudioTrack& t)
{
    if (edit == nullptr || recNow())
        return;

    auto name = t.getName();
    juce::Component::SafePointer<MainComponent> safeThis (this);
    juce::ReferenceCountedObjectPtr<te::AudioTrack> trackPtr (&t);
    auto* editAtRequest = edit.get();

    auto options = juce::MessageBoxOptions{}
                       .withIconType (juce::MessageBoxIconType::QuestionIcon)
                       .withTitle (sk ("Zmazať stopu"))
                       .withMessage (sk ("Naozaj odstrániť stopu „") + name + sk ("“?\n(Dá sa vrátiť cez UNDO – Ctrl+Z. Zvukový súbor ostane v priečinku skladby.)"))
                       .withButton (sk ("Odstrániť"), 1)
                       .withButton (sk ("Zrušiť"), 0);

    juce::AlertWindow::showAsync (options, [safeThis, trackPtr, editAtRequest] (int result)
    {
        if (result != 1 || safeThis == nullptr || safeThis->edit == nullptr)
            return;

        // kym bolo otvorene okno, mohla sa zmenit skladba alebo zacat nahravanie
        auto& ed = *safeThis->edit;

        if (&ed != editAtRequest || ed.getTransport().isRecording()
             || ! te::getAudioTracks (ed).contains (trackPtr.get()))
            return;

        // odstranenie ide do historie - da sa vratit cez UNDO (Ctrl+Z)
        safeThis->deleteTrackWithHistory (*trackPtr);
    });
}

void MainComponent::updateTransportButtons()
{
    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();

    recordButton.setButtonText (transport.isRecording() ? sk ("■ UKONČIŤ NAHRÁVANIE") : sk ("NAHRÁVAŤ  (R)"));
    playButton.setButtonText (transport.isPlaying() && ! transport.isRecording() ? sk ("PAUZA  (medzerník)")
                                                                                 : sk ("PREHRAŤ  (medzerník)"));

    for (auto* b : { &newSongButton, &openSongButton, &exportButton, &audioSettingsButton })
        b->setEnabled (! transport.isRecording());

    diagnosticsButton.setEnabled (! transport.isRecording() && ! transport.isPlaying());

    inputCombo.setEnabled (! transport.isRecording());
}

//==============================================================================
void MainComponent::timerCallback()
{
    {   static double lastT = 0; const double nowT = juce::Time::getMillisecondCounterHiRes();
        if (lastT > 0 && nowT - lastT > 80) RAFA_T ("timerStall " + juce::String (nowT - lastT, 0) + " ms");
        if (lastT > 0 && nowT - lastT > 250)   // zablokovane hlavne vlakno (obrazovka aj riadenie motora stoja) - do Diagnostiky
        {
            dropoutLog.add (juce::Time::getCurrentTime().formatted ("%H:%M:%S") + "  hlavne vlakno stalo " + juce::String (nowT - lastT, 0) + " ms");
            while (dropoutLog.size() > 60) dropoutLog.remove (0);
        }
        lastT = nowT; }

    {
        auto db = meteredDevice != nullptr ? meterClient.getAndClearAudioLevel (0).dB : -100.0f;
        const float pk = audioWatch.inputPeak.exchange (0.0f, std::memory_order_relaxed);
        db = juce::jmax (db, juce::Decibels::gainToDecibels (pk, -100.0f));   // aj pri vypnutom MONITOR
        inputMeterDb = db > inputMeterDb ? db : juce::jmax (db, inputMeterDb - 1.5f);

        if (! webUIActive)
            inputMeter.setLevelDb (db);
    }

    checkGuitarTap();
    checkLoopRecordingPass();
    checkFlyingLayer();
    maintainLoopBridge();
    syncTrackMeters();
    syncOutputMeter();

    if (saveDueMs != 0 && juce::Time::getMillisecondCounter() >= saveDueMs
         && edit != nullptr && ! recNow())
    {
        saveDueMs = 0;
        saveEdit (true);
    }

    // nahravanie sa zastavilo samo (napr. zvukove zariadenie sa pri starte prave pripajalo)
    if (edit != nullptr && currentRecordingTrack != nullptr && ! pendingRecordingCheck
         && ! recNow()
         && juce::Time::getMillisecondCounter() > recordingStartedMs + 1500)
    {
        juce::Logger::writeToLog ("Nahravanie sa prerusilo bez STOP");
        edit->getTransport().stop (false, false);
        loopRecordPass = false;
        trackList.setRecordingTrack (nullptr);
        currentRecordingTrack = nullptr;
        updateTransportButtons();
        setStatus (sk ("Nahrávanie sa prerušilo – zvukové zariadenie sa práve pripájalo. Stlač REC znova."), RafaColours::accent);
    }

    if (pendingRecordingCheck)
        checkFinishedRecording();

    if (edit != nullptr)
    {
        auto secs = edit->getTransport().getPosition().inSeconds();
        auto mins = (int) (secs / 60.0);
        timeLabel.setText (juce::String::formatted ("%d:%04.1f", mins, secs - mins * 60.0),
                           juce::dontSendNotification);
        timeLabel.setColour (juce::Label::textColourId,
                             recNow() ? RafaColours::record : RafaColours::text);

        trackList.updatePlayhead();
    }

    if (++timerTicks % 6 == 0)
    {
        trackList.refreshIfChanged();

        if (trackList.getHeight() != trackList.getIdealHeight())
            trackList.setSize (trackViewport.getMaximumVisibleWidth(), trackList.getIdealHeight());
    }

    if (timerTicks % 60 == 0)   // kazde 2 s: nebol prave zapojeny BEAM?
        rememberOrRestorePreferredInput (false);

    if (timerTicks % 15 == 0)
        updateDeviceInfo();

    checkAudioDropouts();

    if (webUIActive)
    {
        if (timerTicks % 2 == 0)
            sendStateToWeb();

        if (timerTicks % 6 == 0)
            sendTracksToWebIfChanged (false);
    }
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &engine.getDeviceManager())
    {
        // zmenilo sa zvukove zariadenie (napr. pripojene kombo alebo zmena v nastaveniach)
        rememberOrRestorePreferredInput (true);
        detachMeter();
        detachOutputMeter();
        ensureMonoInputs();
        applyMonitoring();
        applyInputGain();
        refreshInputList();
        attachMeterToSelectedInput();
        updateDeviceInfo();

        if (edit != nullptr && ! recNow())
            edit->getTransport().ensureContextAllocated();
    }
    else if (edit != nullptr && source == &edit->getTransport())
    {
        updateTransportButtons();
    }
}

//==============================================================================
/*  Preferovany vstup (napr. BEAM Mini).
    - Ked pouzivatel zvoli vstup v Nastaveniach a preferovany vstup je prave dostupny,
      zapamata sa ako novy preferovany.
    - Ked preferovany vstup nie je zvoleny, ale je dostupny (kombo sa prave zapojilo
      alebo bolo zapojene az po spusteni), program ho zvoli sam.
    - Kym si pouzivatel nic nezvolil, preferuje sa vstup s "BEAM" v nazve. */
void MainComponent::rememberOrRestorePreferredInput (bool userChange)
{
    static bool busy = false;

    if (busy || (edit != nullptr && recNow()))
        return;

    auto& adm = engine.getDeviceManager().deviceManager;
    auto* type = adm.getCurrentDeviceTypeObject();

    if (type == nullptr || ! type->hasSeparateInputsAndOutputs())
        return;   // ASIO: vstup a vystup su jedno zariadenie, nic nemenime

    auto available = type->getDeviceNames (true);
    auto setup = adm.getAudioDeviceSetup();
    auto current = setup.inputDeviceName;
    auto preferred = settings->getValue ("preferredInput");

    if (preferred.isEmpty())
        for (auto& n : available)
            if (n.containsIgnoreCase ("BEAM")) { preferred = n; break; }

    if (preferred.isEmpty())
        return;

    const bool preferredAvailable = available.contains (preferred);

    if (userChange && current.isNotEmpty() && current != preferred && preferredAvailable)
    {
        // pouzivatel vedome zvolil iny vstup, hoci preferovany je k dispozicii
        settings->setValue ("preferredInput", current);
        settings->saveIfNeeded();
        juce::Logger::writeToLog ("Preferovany vstup zmeneny na: " + current);
        return;
    }

    if (current == preferred || ! preferredAvailable)
        return;

    settings->setValue ("preferredInput", preferred);
    settings->saveIfNeeded();

    setup.inputDeviceName = preferred;
    setup.useDefaultInputChannels = true;

    busy = true;
    auto err = adm.setAudioDeviceSetup (setup, true);
    busy = false;

    juce::Logger::writeToLog ("Automaticky zvoleny vstup: " + preferred + (err.isNotEmpty() ? " – chyba: " + err : juce::String()));

    if (err.isEmpty())
        setStatus (sk ("Vstup prepnutý na ") + preferred, RafaColours::play);
}

//==============================================================================
// Vypadky zvuku: pocitadlo + zaznam okolnosti (pre diagnostiku praskania)
void MainComponent::checkAudioDropouts()
{
    auto& dm = engine.getDeviceManager();
    cpuPeak = juce::jmax (cpuPeak, (float) dm.getCpuUsage());

    auto* dev = dm.deviceManager.getCurrentAudioDevice();
    int newEvents = 0;

    const int late = audioWatch.lateBlocks.load();
    if (late > lastLate) newEvents += late - lastLate;
    lastLate = late;

    if (dev != nullptr)
    {
        const int x = dev->getXRunCount();   // ASIO / DirectSound; WASAPI vracia -1
        if (x >= 0)
        {
            if (lastXruns >= 0 && x > lastXruns) newEvents = juce::jmax (newEvents, x - lastXruns);
            lastXruns = x;
        }
    }

    // pri spusteni programu a po zmene zvukoveho zariadenia / buffra sa ovladac chvilu ustaluje -
    // jednorazove trhnutia vtedy nie su vypadky pri hrani (nerataju sa)
    {
        const auto now = juce::Time::getMillisecondCounter();
        const juce::String devKey = dev == nullptr ? juce::String() : dev->getName() + "|" + juce::String (dev->getCurrentBufferSizeSamples())
                                                                       + "|" + juce::String (dev->getCurrentSampleRate());
        if (devKey != dropoutDevKey)
        {
            dropoutDevKey = devKey;
            dropoutQuietUntil = now + 3000;
        }

        if (now < dropoutQuietUntil)
        {
            cpuPeak = 0.0f;
            return;
        }
    }

    if (newEvents <= 0)
        return;

    dropouts += newEvents;

    juce::String ctx;
    ctx << juce::Time::getCurrentTime().formatted ("%H:%M:%S") << "  +" << newEvents
        << "  CPU " << juce::roundToInt (dm.getCpuUsage() * 100.0f) << " % (max " << juce::roundToInt (cpuPeak * 100.0f) << " %)"
        << "  najdlhsia medzera " << juce::String (audioWatch.worstGapMs.load(), 1) << " ms";

    if (dev != nullptr)
        ctx << "  buffer " << dev->getCurrentBufferSizeSamples() << " @ " << juce::roundToInt (dev->getCurrentSampleRate()) << " Hz";

    if (edit != nullptr)
    {
        auto& tr = edit->getTransport();
        ctx << "  stopy " << te::getAudioTracks (*edit).size()
            << (tr.isRecording() ? "  NAHRAVA" : tr.isPlaying() ? "  HRA" : "  stoji")
            << (tr.looping ? "  LOOP" : "");
    }

    dropoutLog.add (ctx);
    while (dropoutLog.size() > 60) dropoutLog.remove (0);
    juce::Logger::writeToLog ("Vypadok zvuku: " + ctx);

    static juce::uint32 lastWarn = 0;
    const auto nowMs = juce::Time::getMillisecondCounter();

    if ((edit == nullptr || ! recNow()) && nowMs - lastWarn > 20000)
    {
        lastWarn = nowMs;
        setStatus (sk ("Výpadok zvuku (spolu ") + juce::String (dropouts)
                     + sk ("). Ak počuť praskanie, zvoľ v SETTINGS väčší Buffer."), RafaColours::accent);
    }
}

void MainComponent::resetAudioDropouts()
{
    dropouts = 0; cpuPeak = 0.0f; dropoutLog.clear();
    audioWatch.worstGapMs.store (0.0);
    setStatus (sk ("Počítadlo výpadkov zvuku vynulované."), RafaColours::play);
}

void MainComponent::setBufferSize (int samples)
{
    if (edit != nullptr && recNow())
        return;

    auto& adm = engine.getDeviceManager().deviceManager;
    auto setup = adm.getAudioDeviceSetup();
    setup.bufferSize = samples;
    auto err = adm.setAudioDeviceSetup (setup, true);

    if (err.isNotEmpty())
        setStatus (sk ("Buffer sa nedá zmeniť: ") + err, RafaColours::accent);
    else if (auto* dev = adm.getCurrentAudioDevice())
        setStatus (sk ("Buffer: ") + juce::String (dev->getCurrentBufferSizeSamples()) + sk (" vzoriek (")
                     + juce::String (dev->getCurrentBufferSizeSamples() * 1000.0 / juce::jmax (1.0, dev->getCurrentSampleRate()), 1)
                     + sk (" ms). Ak praská, zvoľ väčší."), RafaColours::play);
}

// rucny posun nahravok (ms) pre vsetky vstupy - jemne doladenie synchronizacie vrstiev
void MainComponent::setRecordOffsetMs (double ms)
{
    ms = juce::jlimit (-200.0, 200.0, ms);
    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* w = dm.getWaveInDevice (i))
            w->setRecordAdjustmentMs (ms);

    settings->setValue ("recordOffsetMs", ms);
    settings->saveIfNeeded();
}

double MainComponent::getRecordOffsetMs() const
{
    return settings->getDoubleValue ("recordOffsetMs", 0.0);
}

//==============================================================================
// Zaznam udalosti (udalosti.txt v priecinku RAFA MUSIC STUDIO) - na dohladanie chyb u pouzivatela
void MainComponent::logEvent (const juce::String& text)
{
    auto f = RafaPaths::getRootFolder().getChildFile ("udalosti.txt");

    if (f.getSize() > 400 * 1024)
    {
        auto old = RafaPaths::getRootFolder().getChildFile ("udalosti_stare.txt");
        old.deleteFile();
        f.moveFileTo (old);
    }

    f.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S") + "  " + text + "\n", false, false, "\n");
}
