(() => {
  const MIN_TEMP = 16.0;
  const MAX_TEMP = 31.0;
  const START_ANG = 135;
  const SWEEP_ANG = 270;

  let ws = null;
  let liveConnected = false;
  let draggingDial = false;
  let customHost = localStorage.getItem('cn105_host') || '';

  // Faithful default / local simulator state matching ESP32-S3 firmware JSON schema
  let state = {
    power: true,
    mode: 'heat',
    targetTempC: 22.0,
    roomTempC: 21.4,
    acInternalTempC: 21.8,
    fan: 'auto',
    vane: 'auto',
    operating: true,
    compressorFreqHz: 42,
    cn105Connected: false,
    simulationMode: true,
    remoteTempActive: true,
    remoteTempSource: 'Living Room',
    activeSensorMac: 'A4:C1:38:4F:12:01',
    diagnostics: {
      fwVersion: '1.0.0',
      uptimeSec: 120,
      rxPackets: 184,
      txPackets: 186,
      wifiRssi: -54,
      ip: 'Local Simulator',
      apMode: false,
      freeHeapKb: 268,
      psramKb: 2048,
      mqttConnected: false,
      matterReady: false,
      matterPairingCode: ''
    },
    sensors: [
      { mac: 'A4:C1:38:4F:12:01', alias: 'LR · Salón', temperatureC: 21.2, humidityPct: 46, batteryPct: 94, rssi: -58, ageSec: 3, simulated: true },
      { mac: 'A4:C1:38:8B:77:02', alias: 'R1 · Habitación 1', temperatureC: 20.1, humidityPct: 50, batteryPct: 91, rssi: -64, ageSec: 4, simulated: true },
      { mac: 'A4:C1:38:91:C3:03', alias: 'R4 · Habitación 4', temperatureC: 21.8, humidityPct: 48, batteryPct: 97, rssi: -61, ageSec: 2, simulated: true },
      { mac: 'A4:C1:38:55:D1:04', alias: 'KT · Cocina', temperatureC: 22.3, humidityPct: 52, batteryPct: 88, rssi: -65, ageSec: 5, simulated: true },
      { mac: 'A4:C1:38:66:E2:05', alias: 'R3 · Habitación 3', temperatureC: 20.4, humidityPct: 51, batteryPct: 89, rssi: -67, ageSec: 4, simulated: true },
      { mac: 'A4:C1:38:77:F3:06', alias: 'R2 · Habitación 2', temperatureC: 19.8, humidityPct: 49, batteryPct: 93, rssi: -70, ageSec: 6, simulated: true }
    ],
    schedules: [
      { id: 'morning_warm', label: 'Morning Warm-Up', enabled: false, hour: 7, minute: 15, daysMask: 31, power: true, mode: 'heat', targetTempC: 22.0 },
      { id: 'kids_bath', label: 'Kids Evening Bath Pre-Warm', enabled: false, hour: 19, minute: 30, daysMask: 127, power: true, mode: 'heat', targetTempC: 23.0 },
      { id: 'night_off', label: 'Night Sleep Eco Off', enabled: false, hour: 23, minute: 0, daysMask: 127, power: false, mode: 'heat', targetTempC: 21.0 }
    ],
    airflowGuardActive: false,
    autoZoningEnabled: true,
    hysteresisC: 0.4,
    zones: [
      { id: 1, code: 'R1', name: 'Habitación 1 (Ramal Dcho · Enfrente)', enabled: true, targetTempC: 21.0, sensorMac: 'A4:C1:38:8B:77:02', roomTempC: 20.1, demanding: true, requestedPct: 75, effectivePct: 75, actualPct: 75, online: true, moving: false, jammed: false, peakCurrentMa: 580 },
      { id: 2, code: 'LR', name: 'Salón · Alivio (Final Dcho · 120 Ω)', enabled: true, targetTempC: 22.0, sensorMac: 'A4:C1:38:4F:12:01', roomTempC: 21.2, demanding: true, requestedPct: 75, effectivePct: 75, actualPct: 75, online: true, moving: false, jammed: false, peakCurrentMa: 640 },
      { id: 3, code: 'R4', name: 'Habitación 4 (Ramal Izq · Lado Baño)', enabled: true, targetTempC: 21.0, sensorMac: 'A4:C1:38:91:C3:03', roomTempC: 21.8, demanding: false, requestedPct: 0, effectivePct: 0, actualPct: 0, online: true, moving: false, jammed: false, peakCurrentMa: 610 },
      { id: 4, code: 'KT', name: 'Cocina (Ramal Izq · Enfrente)', enabled: false, targetTempC: 19.5, sensorMac: 'A4:C1:38:55:D1:04', roomTempC: 22.3, demanding: false, requestedPct: 0, effectivePct: 0, actualPct: 0, online: true, moving: false, jammed: false, peakCurrentMa: 550 },
      { id: 5, code: 'R3', name: 'Habitación 3 (Ramal Izq · Lado Baño)', enabled: true, targetTempC: 21.0, sensorMac: 'A4:C1:38:66:E2:05', roomTempC: 20.4, demanding: true, requestedPct: 75, effectivePct: 75, actualPct: 75, online: true, moving: false, jammed: false, peakCurrentMa: 590 },
      { id: 6, code: 'R2', name: 'Habitación 2 (Final Izq Fondo · 120 Ω)', enabled: true, targetTempC: 21.0, sensorMac: 'A4:C1:38:77:F3:06', roomTempC: 19.8, demanding: true, requestedPct: 100, effectivePct: 100, actualPct: 100, online: true, moving: false, jammed: false, peakCurrentMa: 620 }
    ]
  };

  const MIN_SAFE_TOTAL_OPEN_PCT = 300;  // PEAD-SM100JA (10 kW, 1440 m3/h LOW) without barometric bypass
  const MIN_SATISFIED_FLOOR_PCT = 20;   // Cracked-vent floor avoids duct whistle & static spikes
  let localVirtualTempC = null;

  function evaluateLocalAutoZoning() {
    if (!state.zones) return;
    const isCool = state.mode === 'cool' || state.mode === 'dry';
    const hyst = Number(state.hysteresisC || 0.4);
    let maxErr = -999;
    let leadZone = null;

    state.zones.forEach((z) => {
      const s = (state.sensors || []).find((x) => x.mac === z.sensorMac);
      z.roomTempC = s ? s.temperatureC : null;
      if (!state.autoZoningEnabled) return;

      if (!z.enabled) {
        z.demanding = false;
        z.requestedPct = 0;
        return;
      }
      if (z.roomTempC == null) {
        z.demanding = !!state.power;
        z.requestedPct = 60;
        return;
      }
      const err = isCool ? (z.roomTempC - z.targetTempC) : (z.targetTempC - z.roomTempC);
      if (z.demanding) {
        if (err <= -hyst) z.demanding = false;
      } else {
        if (err >= hyst) z.demanding = true;
      }

      if (!z.demanding) {
        z.requestedPct = MIN_SATISFIED_FLOOR_PCT;
      } else {
        if (err >= 1.0) z.requestedPct = 100;
        else if (err >= 0.5) z.requestedPct = 75;
        else if (err >= 0.0) z.requestedPct = 50;
        else z.requestedPct = 30;
        if (err > maxErr) {
          maxErr = err;
          leadZone = z;
        }
      }
    });

    if (state.autoZoningEnabled) {
      // Pure Virtual Temperature Injection (CN105 0x07 RAM-only) + 0.5 C slew-rate limiter:
      // Leaves state.targetTempC (wall setpoint) untouched and feeds exact ΔT to Mitsubishi PI.
      const baseTarget = Number(state.targetTempC || 21.0);
      let desiredVirtual;
      if (leadZone) {
        const clampedErr = Math.max(0, Math.min(6.0, maxErr));
        desiredVirtual = isCool ? (baseTarget + clampedErr) : (baseTarget - clampedErr);
      } else {
        desiredVirtual = isCool ? (baseTarget - 1.5) : (baseTarget + 1.5);
      }
      desiredVirtual = Math.round(Math.max(10.0, Math.min(38.0, desiredVirtual)) * 2) / 2;

      if (localVirtualTempC == null) {
        localVirtualTempC = desiredVirtual;
      } else if (Math.abs(desiredVirtual - localVirtualTempC) >= 0.49) {
        localVirtualTempC += desiredVirtual > localVirtualTempC ? 0.5 : -0.5;
        localVirtualTempC = Math.round(localVirtualTempC * 2) / 2;
      }

      state.remoteTempActive = true;
      state.roomTempC = localVirtualTempC;
      state.remoteTempSource = leadZone
        ? `Auto 0x07 Virtual · Lead ${leadZone.code} (ΔT ${maxErr >= 0 ? '+' : ''}${maxErr.toFixed(1)}°C)`
        : 'Todas en Consigna · 0x07 Idle';
    } else {
      localVirtualTempC = null;
    }
    recomputeLocalAirflowSafety();
  }

  function recomputeLocalAirflowSafety() {
    if (!state.zones) return;
    let sum = 0;
    state.zones.forEach((z) => {
      z.effectivePct = z.requestedPct;
      sum += z.jammed ? z.actualPct : z.effectivePct;
    });
    if (sum >= MIN_SAFE_TOTAL_OPEN_PCT) {
      state.airflowGuardActive = false;
      return;
    }
    state.airflowGuardActive = true;
    let deficit = MIN_SAFE_TOTAL_OPEN_PCT - sum;
    // Match firmware GrilleZoneBus relief order: LR (Salón, idx 1) first, KT (idx 3) last
    const reliefOrder = [1, 0, 2, 4, 5, 3];
    for (const idx of reliefOrder) {
      if (deficit <= 0) break;
      const z = state.zones[idx];
      if (!z || z.jammed) continue;
      const add = Math.min(deficit, 100 - z.effectivePct);
      z.effectivePct += add;
      deficit -= add;
    }
  }

  // --- SVG Circular Arc Helpers ---
  function polarToCartesian(cx, cy, r, angleDeg) {
    const rad = (angleDeg * Math.PI) / 180.0;
    return { x: cx + r * Math.cos(rad), y: cy + r * Math.sin(rad) };
  }

  function describeArc(cx, cy, r, startAngle, sweepAngle) {
    const start = polarToCartesian(cx, cy, r, startAngle);
    const end = polarToCartesian(cx, cy, r, startAngle + Math.max(0.5, sweepAngle));
    const largeArcFlag = sweepAngle > 180 ? '1' : '0';
    return `M ${start.x.toFixed(2)} ${start.y.toFixed(2)} A ${r} ${r} 0 ${largeArcFlag} 1 ${end.x.toFixed(2)} ${end.y.toFixed(2)}`;
  }

  function tempToAngle(temp) {
    const clamped = Math.min(MAX_TEMP, Math.max(MIN_TEMP, temp));
    const ratio = (clamped - MIN_TEMP) / (MAX_TEMP - MIN_TEMP);
    return START_ANG + ratio * SWEEP_ANG;
  }

  function pointToTemp(clientX, clientY) {
    const svg = document.getElementById('dialSvg');
    const rect = svg.getBoundingClientRect();
    const cx = rect.left + rect.width / 2;
    const cy = rect.top + rect.height / 2;
    let deg = (Math.atan2(clientY - cy, clientX - cx) * 180) / Math.PI;
    if (deg < 0) deg += 360;
    let rel = deg - START_ANG;
    if (rel < 0) rel += 360;
    if (rel > SWEEP_ANG) {
      rel = rel > SWEEP_ANG + (360 - SWEEP_ANG) / 2 ? 0 : SWEEP_ANG;
    }
    const raw = MIN_TEMP + (rel / SWEEP_ANG) * (MAX_TEMP - MIN_TEMP);
    return Math.round(raw * 2) / 2;
  }

  // --- Network / Command Dispatch ---
  function getBaseHttpUrl() {
    if (customHost) return `http://${customHost}`;
    if (location.protocol.startsWith('http') && location.hostname && location.hostname !== 'localhost' && location.hostname !== '127.0.0.1') {
      return location.origin;
    }
    return '';
  }

  function connectWebSocket() {
    if (ws) {
      try { ws.close(); } catch (_) {}
      ws = null;
    }
    const base = getBaseHttpUrl();
    if (!base) {
      liveConnected = false;
      render();
      return;
    }
    const wsUrl = base.replace(/^http/, 'ws') + '/ws';
    try {
      ws = new WebSocket(wsUrl);
      ws.onopen = () => {
        liveConnected = true;
        render();
      };
      ws.onmessage = (ev) => {
        try {
          const incoming = JSON.parse(ev.data);
          state = { ...state, ...incoming };
          render();
        } catch (_) {}
      };
      ws.onclose = () => {
        liveConnected = false;
        render();
        setTimeout(connectWebSocket, 4000);
      };
      ws.onerror = () => {
        liveConnected = false;
      };
    } catch (_) {
      liveConnected = false;
      render();
    }
  }

  function sendCommand(patch) {
    // Optimistic local state update (<16ms UI response!) without clobbering state.zones array
    const { zones: _zPatch, zoneId: _zId, openPct: _zPct, clearJamZoneId: _cId, zoneConfig: _zc, ...acPatch } = patch;
    Object.assign(state, acPatch);
    if (patch.activeSensorMac !== undefined) {
      if (patch.activeSensorMac === 'wall_panel') {
        state.remoteTempActive = false;
        state.remoteTempSource = 'wall_panel';
        state.roomTempC = state.acInternalTempC;
      } else {
        const found = state.sensors.find((s) => s.mac === patch.activeSensorMac);
        if (found) {
          state.remoteTempActive = true;
          state.remoteTempSource = found.alias;
          state.roomTempC = found.temperatureC;
        }
      }
    }
    render();

    if (liveConnected && ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify(patch));
    } else {
      const base = getBaseHttpUrl();
      if (base) {
        fetch(`${base}/api/control`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(patch)
        }).catch(() => {});
      }
    }
  }

  // --- Render UI ---
  function render() {
    document.body.dataset.mode = state.mode;
    document.body.dataset.power = String(state.power);

    const dot = document.getElementById('connDot');
    const statusTxt = document.getElementById('connStatusText');
    const simBanner = document.getElementById('simBanner');
    if (liveConnected) {
      dot.classList.remove('sim');
      statusTxt.textContent = state.cn105Connected
        ? `Live CN105 · ${state.diagnostics?.ip || ''}`
        : (state.simulationMode
            ? `ESP32 Bench Sim · ${state.diagnostics?.ip || ''}`
            : `Waiting for AC (CN105) · ${state.diagnostics?.ip || ''}`);
      simBanner.classList.add('hidden');
    } else {
      dot.classList.add('sim');
      statusTxt.textContent = 'Interactive Simulator (ESP32-S3 Offline)';
      simBanner.classList.remove('hidden');
    }

    document.getElementById('powerBtn').classList.toggle('active', !!state.power);
    document.getElementById('targetTempDisplay').textContent = Number(state.targetTempC).toFixed(1);
    document.getElementById('wallInternalTemp').textContent = `${Number(state.acInternalTempC).toFixed(1)}°C`;

    const srcName = state.remoteTempActive ? state.remoteTempSource : 'Wall Panel (PAC-YT52CRA)';
    document.getElementById('activeSensorText').textContent = `Room (${srcName}) · ${Number(state.roomTempC).toFixed(1)}°C`;

    const modeMap = { heat: 'HEATING', cool: 'COOLING', dry: 'DRY DEHUMIDIFY', fan_only: 'FAN ONLY', auto: 'AUTO CLIMATE' };
    document.getElementById('dialModeLabel').textContent = state.power ? (modeMap[state.mode] || 'CLIMATE') : 'STANDBY OFF';

    document.getElementById('compressorBadge').textContent = !state.power
      ? 'System Off · Wall LED Off'
      : state.operating
        ? `Compressor ${state.compressorFreqHz} Hz · Active`
        : 'Target Reached · Fan Circulating';

    // Update SVG Dial geometry
    document.getElementById('dialTrackPath').setAttribute('d', describeArc(130, 130, 102, START_ANG, SWEEP_ANG));
    const tAng = tempToAngle(state.targetTempC);
    document.getElementById('dialProgressPath').setAttribute('d', describeArc(130, 130, 102, START_ANG, tAng - START_ANG));
    const thumbPt = polarToCartesian(130, 130, 102, tAng);
    const thumb = document.getElementById('dialThumb');
    thumb.setAttribute('cx', thumbPt.x.toFixed(2));
    thumb.setAttribute('cy', thumbPt.y.toFixed(2));

    const rAng = tempToAngle(state.roomTempC);
    const roomPt = polarToCartesian(130, 130, 102, rAng);
    const rTick = document.getElementById('dialRoomTick');
    rTick.setAttribute('cx', roomPt.x.toFixed(2));
    rTick.setAttribute('cy', roomPt.y.toFixed(2));

    // Pills & Chips
    document.querySelectorAll('#modeGrid .mode-pill').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.mode === state.mode);
    });
    document.querySelectorAll('#fanGrid .chip').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.fan === String(state.fan));
    });
    document.querySelectorAll('#vaneGrid .chip').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.vane === String(state.vane));
    });

    renderZones();
    renderSensors();
    renderSchedules();
    renderDiagnostics();
  }

  function renderZones() {
    const list = document.getElementById('zoneList');
    if (!list || !state.zones) return;

    const isAuto = !!state.autoZoningEnabled;
    document.getElementById('zoningAutoBtn')?.classList.toggle('active', isAuto);
    document.getElementById('zoningManualBtn')?.classList.toggle('active', !isAuto);
    document.getElementById('hystPickerWrap')?.classList.toggle('hidden', !isAuto);
    document.getElementById('manualScenesRow')?.classList.toggle('hidden', isAuto);
    const hystSel = document.getElementById('hystSelect');
    if (hystSel) hystSel.value = String(state.hysteresisC ?? 0.4);

    const totalOpen = state.zones.reduce((acc, z) => acc + Number(z.actualPct ?? z.effectivePct ?? 0), 0);
    const flowBadge = document.getElementById('totalFlowBadge');
    if (flowBadge) flowBadge.textContent = `${totalOpen}% / 600% Flow`;

    const banner = document.getElementById('airflowGuardBanner');
    if (banner) banner.classList.toggle('hidden', !state.airflowGuardActive);

    const sensorOpts = (selectedMac) => {
      let opts = `<option value="">(No BLE Sensor — 60% fallback)</option>`;
      (state.sensors || []).forEach((s) => {
        opts += `<option value="${s.mac}" ${s.mac === selectedMac ? 'selected' : ''}>${s.alias} (${Number(s.temperatureC).toFixed(1)}°C)</option>`;
      });
      return opts;
    };

    list.innerHTML = state.zones.map((z) => {
      const bypassed = !z.jammed && z.effectivePct > z.requestedPct;
      const isCool = state.mode === 'cool' || state.mode === 'dry';
      let statusTag = `<span class="zone-status-tag">0.0 mA · Silent</span>`;
      if (z.jammed) {
        statusTag = `<span class="zone-status-tag jam">⚠️ Jammed (${z.peakCurrentMa || 1780} mA)</span>`;
      } else if (z.moving) {
        statusTag = `<span class="zone-status-tag moving">Moving → ${z.effectivePct}%</span>`;
      } else if (bypassed) {
        statusTag = `<span class="zone-status-tag bypass">🛡️ Relief ${z.effectivePct}% (req ${z.requestedPct}%)</span>`;
      } else if (isAuto && !z.enabled) {
        statusTag = `<span class="zone-status-tag" style="opacity:0.65;">⏸️ Zone Off</span>`;
      } else if (isAuto && z.demanding) {
        statusTag = `<span class="zone-status-tag moving">${isCool ? '❄️ Cooling' : '🔥 Heating'} (${z.effectivePct}%)</span>`;
      } else if (isAuto && !z.demanding) {
        statusTag = `<span class="zone-status-tag">✅ At Target · ${z.effectivePct}% Floor</span>`;
      }

      const simJamBtn = !liveConnected
        ? `<button class="mini-btn" data-sim-jam="${z.id}" title="Simulate stiff grille jam">${z.jammed ? 'Clear Jam' : 'Sim Jam'}</button>`
        : (z.jammed ? `<button class="mini-btn" data-clear-jam="${z.id}">Retry / Clear</button>` : '');

      const roomTempStr = z.roomTempC != null ? `${Number(z.roomTempC).toFixed(1)}°C` : '—';

      const controlsHtml = isAuto
        ? `<div class="zone-auto-row">
             <div class="zone-temp-ctrl">
               <button class="${z.enabled ? 'accent-btn' : 'mini-btn'}" data-zone-en="${z.id}">${z.enabled ? 'ON' : 'OFF'}</button>
               <span class="zone-temp-now">Now ${roomTempStr}</span>
               <button class="mini-btn" data-zone-tminus="${z.id}">−0.5</button>
               <span class="zone-target-pill">${Number(z.targetTempC).toFixed(1)}°C</span>
               <button class="mini-btn" data-zone-tplus="${z.id}">+0.5</button>
             </div>
             <div style="display:flex;align-items:center;gap:6px;">
               <select class="zone-sensor-select" data-zone-sensor="${z.id}">${sensorOpts(z.sensorMac)}</select>
               ${simJamBtn}
             </div>
           </div>`
        : `<div class="zone-slider-row">
             <input class="zone-slider" type="range" min="0" max="100" step="5" value="${z.requestedPct}" data-zone-slider="${z.id}" />
             ${simJamBtn}
           </div>`;

      return `
        <div class="zone-card ${z.jammed ? 'jammed' : ''} ${z.moving ? 'moving' : ''} ${isAuto && !z.enabled ? 'off-zone' : ''}">
          <div class="zone-top">
            <div>
              <div class="zone-title">DIP #${z.id} · ${z.code} — ${z.name}</div>
              <div class="zone-sub">Servo DS3218 · Actual: <b>${z.actualPct}%</b> · Target: <b>${z.effectivePct}%</b>${isAuto ? ` · Band ±${state.hysteresisC}°C` : ''}</div>
            </div>
            <div class="zone-badges">
              ${statusTag}
              <span class="zone-pct">${z.effectivePct}%</span>
            </div>
          </div>
          ${controlsHtml}
        </div>`;
    }).join('');

    list.querySelectorAll('[data-zone-slider]').forEach((inp) => {
      inp.onchange = () => {
        const id = Number(inp.dataset.zoneSlider);
        const pct = Number(inp.value);
        const z = state.zones.find((x) => x.id === id);
        if (z) z.requestedPct = pct;
        if (!liveConnected) recomputeLocalAirflowSafety();
        sendCommand({ zoneId: id, openPct: pct });
      };
    });

    list.querySelectorAll('[data-zone-en]').forEach((btn) => {
      btn.onclick = () => {
        const id = Number(btn.dataset.zoneEn);
        const z = state.zones.find((x) => x.id === id);
        if (!z) return;
        z.enabled = !z.enabled;
        if (!liveConnected) evaluateLocalAutoZoning();
        sendCommand({ zoneConfig: { id, enabled: z.enabled } });
      };
    });

    list.querySelectorAll('[data-zone-tminus]').forEach((btn) => {
      btn.onclick = () => {
        const id = Number(btn.dataset.zoneTminus);
        const z = state.zones.find((x) => x.id === id);
        if (!z) return;
        z.targetTempC = Math.max(MIN_TEMP, +(z.targetTempC - 0.5).toFixed(1));
        if (!liveConnected) evaluateLocalAutoZoning();
        sendCommand({ zoneConfig: { id, targetTempC: z.targetTempC } });
      };
    });

    list.querySelectorAll('[data-zone-tplus]').forEach((btn) => {
      btn.onclick = () => {
        const id = Number(btn.dataset.zoneTplus);
        const z = state.zones.find((x) => x.id === id);
        if (!z) return;
        z.targetTempC = Math.min(30.0, +(z.targetTempC + 0.5).toFixed(1));
        if (!liveConnected) evaluateLocalAutoZoning();
        sendCommand({ zoneConfig: { id, targetTempC: z.targetTempC } });
      };
    });

    list.querySelectorAll('[data-zone-sensor]').forEach((sel) => {
      sel.onchange = () => {
        const id = Number(sel.dataset.zoneSensor);
        const z = state.zones.find((x) => x.id === id);
        if (!z) return;
        z.sensorMac = sel.value;
        if (!liveConnected) evaluateLocalAutoZoning();
        sendCommand({ zoneConfig: { id, sensorMac: z.sensorMac } });
      };
    });

    list.querySelectorAll('[data-clear-jam]').forEach((btn) => {
      btn.onclick = () => sendCommand({ clearJamZoneId: Number(btn.dataset.clearJam) });
    });

    list.querySelectorAll('[data-sim-jam]').forEach((btn) => {
      btn.onclick = () => {
        const id = Number(btn.dataset.simJam);
        const z = state.zones.find((x) => x.id === id);
        if (!z) return;
        z.jammed = !z.jammed;
        if (z.jammed) {
          z.moving = false;
          z.actualPct = Math.min(z.actualPct, 35);
          z.peakCurrentMa = 1780;
        }
        if (state.autoZoningEnabled) evaluateLocalAutoZoning();
        else recomputeLocalAirflowSafety();
        render();
      };
    });
  }

  function renderSensors() {
    const list = document.getElementById('sensorList');
    const roomsTab = document.getElementById('tab-rooms');
    const hdrTitle = roomsTab?.querySelector('h2');
    const hdrSub = roomsTab?.querySelector('.muted');
    const isAuto = !!state.autoZoningEnabled;

    if (hdrTitle && hdrSub) {
      if (isAuto) {
        hdrTitle.textContent = 'BLE Room Thermometers (All Active in Auto Multi-Zone)';
        hdrSub.textContent = 'Every paired sensor controls its own room grille simultaneously; the ESP32-S3 automatically feeds the hungriest room to Mitsubishi CN105.';
      } else {
        hdrTitle.textContent = 'Active Temperature Reference (Manual Mode)';
        hdrSub.textContent = 'In Manual mode (or Phase 1 without motorized grilles), pick the single sensor that drives the Mitsubishi indoor unit via CN105.';
      }
    }

    const wallSelected = !isAuto && (!state.remoteTempActive || state.activeSensorMac === 'wall_panel');
    let html = `
      <div class="sensor-item ${wallSelected ? 'selected' : ''}">
        <div class="sensor-meta">
          <h3>Wall Remote (PAC-YT52CRA)</h3>
          <p>Wired 2-Wire MA Bus · Built-in NTC Thermistor${isAuto ? ' · Automatic backup if BLE fails' : ''}</p>
        </div>
        <div style="display:flex;align-items:center;gap:12px;">
          <div class="sensor-temp-big">${Number(state.acInternalTempC).toFixed(1)}°C</div>
          ${isAuto
            ? `<span class="zone-status-tag">Backup</span>`
            : `<button class="${wallSelected ? 'accent-btn' : 'mini-btn'}" data-select-mac="wall_panel">${wallSelected ? 'Active' : 'Use'}</button>`}
        </div>
      </div>`;

    (state.sensors || []).forEach((s) => {
      const assignedZone = (state.zones || []).find((z) => z.sensorMac === s.mac);
      const sel = isAuto ? !!assignedZone : (state.remoteTempActive && state.activeSensorMac === s.mac);
      const rightCtrl = isAuto
        ? (assignedZone
            ? `<span class="zone-status-tag ${assignedZone.enabled ? 'moving' : ''}">🔗 ${assignedZone.code} (${assignedZone.enabled ? `→ ${Number(assignedZone.targetTempC).toFixed(1)}°C` : 'OFF'})</span>`
            : `<span class="zone-status-tag" style="opacity:0.65;">Unassigned</span>`)
        : `<button class="${sel ? 'accent-btn' : 'mini-btn'}" data-select-mac="${s.mac}">${sel ? 'Active' : 'Use'}</button>`;

      html += `
        <div class="sensor-item ${sel ? 'selected' : ''}">
          <div class="sensor-meta">
            <h3>${s.alias}</h3>
            <p>BLE ${s.mac} · 💧 ${Number(s.humidityPct).toFixed(0)}% · 🔋 ${s.batteryPct}%</p>
          </div>
          <div style="display:flex;align-items:center;gap:8px;">
            <div class="sensor-temp-big">${Number(s.temperatureC).toFixed(1)}°C</div>
            <button class="mini-btn" data-rename-mac="${s.mac}" data-alias="${s.alias}">✎</button>
            ${rightCtrl}
          </div>
        </div>`;
    });
    list.innerHTML = html;

    list.querySelectorAll('[data-select-mac]').forEach((btn) => {
      btn.onclick = () => sendCommand({ activeSensorMac: btn.dataset.selectMac });
    });
    list.querySelectorAll('[data-rename-mac]').forEach((btn) => {
      btn.onclick = () => {
        const next = prompt('Rename room thermometer:', btn.dataset.alias);
        if (!next) return;
        const target = state.sensors.find((x) => x.mac === btn.dataset.renameMac);
        if (target) target.alias = next;
        if (state.activeSensorMac === btn.dataset.renameMac) state.remoteTempSource = next;
        render();
        const base = getBaseHttpUrl();
        if (base) {
          fetch(`${base}/api/sensors/alias`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ mac: btn.dataset.renameMac, alias: next })
          }).catch(() => {});
        }
      };
    });
  }

  function renderSchedules() {
    const list = document.getElementById('scheduleList');
    list.innerHTML = (state.schedules || []).map((r, idx) => {
      const hh = String(r.hour).padStart(2, '0');
      const mm = String(r.minute).padStart(2, '0');
      const summary = r.power ? `ON · ${r.mode.toUpperCase()} · ${Number(r.targetTempC).toFixed(1)}°C` : 'Turn AC OFF';
      return `
        <div class="schedule-item">
          <div class="schedule-meta">
            <h3>${hh}:${mm} — ${r.label}</h3>
            <p>${summary}</p>
          </div>
          <div style="display:flex;align-items:center;gap:8px;">
            <button class="${r.enabled ? 'accent-btn' : 'mini-btn'}" data-tog-sched="${idx}">
              ${r.enabled ? 'Enabled' : 'Paused'}
            </button>
            <button class="mini-btn" data-del-sched="${idx}">✕</button>
          </div>
        </div>`;
    }).join('');

    list.querySelectorAll('[data-tog-sched]').forEach((b) => {
      b.onclick = () => {
        const i = Number(b.dataset.togSched);
        state.schedules[i].enabled = !state.schedules[i].enabled;
        pushSchedules();
      };
    });
    list.querySelectorAll('[data-del-sched]').forEach((b) => {
      b.onclick = () => {
        state.schedules.splice(Number(b.dataset.delSched), 1);
        pushSchedules();
      };
    });
  }

  function pushSchedules() {
    render();
    const base = getBaseHttpUrl();
    if (base) {
      fetch(`${base}/api/schedules`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ schedules: state.schedules })
      }).catch(() => {});
    }
  }

  function renderDiagnostics() {
    const d = state.diagnostics || {};
    document.getElementById('matterCodeText').textContent = d.matterPairingCode || '\u2014';
    const items = [
      ['CN105 Link', state.cn105Connected ? 'Connected (2400 8E1)' : 'Simulated AC Mode'],
      ['CN105 Packets', `RX ${d.rxPackets ?? 0} / TX ${d.txPackets ?? 0}`],
      ['MCU Memory', `${d.freeHeapKb ?? 268} KB Heap · ${d.psramKb ?? 2048} KB PSRAM`],
      ['Wi-Fi / IP', `${d.ip || 'Local'} (${d.wifiRssi ?? -54} dBm)`],
      ['Home Assistant MQTT', d.mqttConnected ? 'Online (Auto-Discovered)' : 'Standby'],
      ['Firmware Version', `v${d.fwVersion || '1.0.0'} (OTA Ready)`]
    ];
    document.getElementById('diagGrid').innerHTML = items
      .map(([k, v]) => `<div class="diag-box"><span>${k}</span><strong>${v}</strong></div>`)
      .join('');
  }

  // --- Wire Up UI Interactions ---
  document.getElementById('powerBtn').onclick = () => sendCommand({ power: !state.power });
  document.getElementById('tempMinusBtn').onclick = () =>
    sendCommand({ targetTempC: Math.max(MIN_TEMP, state.targetTempC - 0.5) });
  document.getElementById('tempPlusBtn').onclick = () =>
    sendCommand({ targetTempC: Math.min(MAX_TEMP, state.targetTempC + 0.5) });

  document.getElementById('activeSensorBadge').onclick = () => switchTab('tab-rooms');

  const dialWrap = document.getElementById('dialWrap');
  dialWrap.addEventListener('pointerdown', (e) => {
    draggingDial = true;
    dialWrap.setPointerCapture(e.pointerId);
    state.targetTempC = pointToTemp(e.clientX, e.clientY);
    render();
  });
  dialWrap.addEventListener('pointermove', (e) => {
    if (!draggingDial) return;
    state.targetTempC = pointToTemp(e.clientX, e.clientY);
    render();
  });
  dialWrap.addEventListener('pointerup', () => {
    if (!draggingDial) return;
    draggingDial = false;
    sendCommand({ targetTempC: state.targetTempC });
  });

  document.querySelectorAll('#modeGrid .mode-pill').forEach((btn) => {
    btn.onclick = () => sendCommand({ power: true, mode: btn.dataset.mode });
  });
  document.querySelectorAll('#fanGrid .chip').forEach((btn) => {
    btn.onclick = () => sendCommand({ fan: btn.dataset.fan });
  });
  document.querySelectorAll('#vaneGrid .chip').forEach((btn) => {
    btn.onclick = () => sendCommand({ vane: btn.dataset.vane });
  });

  function switchTab(tabId) {
    document.querySelectorAll('.tab-panel').forEach((p) => p.classList.toggle('active', p.id === tabId));
    document.querySelectorAll('.bottom-nav .nav-item').forEach((b) => b.classList.toggle('active', b.dataset.tab === tabId));
  }
  document.querySelectorAll('.bottom-nav .nav-item').forEach((btn) => {
    btn.onclick = () => switchTab(btn.dataset.tab);
  });

  document.getElementById('zoningAutoBtn').onclick = () => {
    state.autoZoningEnabled = true;
    if (!liveConnected) evaluateLocalAutoZoning();
    sendCommand({ autoZoningEnabled: true, hysteresisC: state.hysteresisC });
  };
  document.getElementById('zoningManualBtn').onclick = () => {
    state.autoZoningEnabled = false;
    sendCommand({ autoZoningEnabled: false });
  };
  document.getElementById('hystSelect').onchange = (e) => {
    state.hysteresisC = parseFloat(e.target.value) || 0.4;
    if (!liveConnected) evaluateLocalAutoZoning();
    sendCommand({ hysteresisC: state.hysteresisC });
  };

  document.querySelectorAll('[data-scene]').forEach((btn) => {
    btn.onclick = () => {
      const presets = {
        all_open:   { 1: 100, 2: 100, 3: 100, 4: 100, 5: 100, 6: 100 },
        day_living: { 1: 0,   2: 100, 3: 0,   4: 100, 5: 0,   6: 0   },
        night_beds: { 1: 80,  2: 0,   3: 80,  4: 0,   5: 80,  6: 80  },
        test_guard: { 1: 0,   2: 20,  3: 0,   4: 0,   5: 0,   6: 20  }
      };
      const map = presets[btn.dataset.scene];
      if (!map || !state.zones) return;
      const patchZones = [];
      state.zones.forEach((z) => {
        z.requestedPct = map[z.id] ?? 100;
        patchZones.push({ id: z.id, openPct: z.requestedPct });
      });
      if (!liveConnected) recomputeLocalAirflowSafety();
      sendCommand({ zones: patchZones });
    };
  });

  // Virtual PAC-YT52CRA wall panel test buttons (proves 2-way sync UX!)
  document.getElementById('simWallPwr').onclick = () => sendCommand({ power: !state.power });
  document.getElementById('simWallDown').onclick = () =>
    sendCommand({ targetTempC: Math.max(MIN_TEMP, state.targetTempC - 1.0) });
  document.getElementById('simWallUp').onclick = () =>
    sendCommand({ targetTempC: Math.min(MAX_TEMP, state.targetTempC + 1.0) });

  document.getElementById('addScheduleBtn').onclick = () => {
    const label = prompt('Schedule name:', 'Afternoon Cool');
    if (!label) return;
    const timeStr = prompt('Time (HH:MM, 24h):', '16:30') || '16:30';
    const [hh, mm] = timeStr.split(':').map((x) => parseInt(x, 10) || 0);
    const temp = parseFloat(prompt('Target temperature (°C):', '22.5') || '22.5');
    state.schedules.push({
      id: 'sched_' + Date.now(),
      label,
      enabled: true,
      hour: Math.min(23, Math.max(0, hh)),
      minute: Math.min(59, Math.max(0, mm)),
      daysMask: 127,
      power: true,
      mode: state.mode,
      targetTempC: Math.min(MAX_TEMP, Math.max(MIN_TEMP, temp))
    });
    pushSchedules();
  };

  const hostInput = document.getElementById('deviceHostInput');
  hostInput.value = customHost;
  document.getElementById('connectHostBtn').onclick = () => {
    customHost = hostInput.value.trim().replace(/^https?:\/\//, '').replace(/\/$/, '');
    localStorage.setItem('cn105_host', customHost);
    connectWebSocket();
  };

  document.getElementById('saveMqttBtn').onclick = () => {
    const payload = {
      mqtt: {
        enabled: document.getElementById('mqttEnableChk').checked,
        host: document.getElementById('mqttHostInput').value.trim(),
        port: 1883,
        user: document.getElementById('mqttUserInput').value.trim(),
        password: document.getElementById('mqttPassInput').value
      }
    };
    const base = getBaseHttpUrl();
    if (base) {
      fetch(`${base}/api/config`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload)
      }).then(() => alert('MQTT settings saved to ESP32-S3!')).catch(() => alert('Could not reach ESP32-S3.'));
    } else {
      alert('Saved in preview! Connect to ESP32-S3 IP above to push to hardware.');
    }
  };

  document.getElementById('otaUploadBtn').onclick = () => {
    const file = document.getElementById('otaFileInput').files[0];
    const statusEl = document.getElementById('otaStatusText');
    if (!file) {
      statusEl.textContent = 'Select a compiled firmware.bin file first.';
      return;
    }
    const base = getBaseHttpUrl();
    if (!base) {
      statusEl.textContent = 'Enter your ESP32-S3 IP/hostname above to upload OTA over Wi-Fi.';
      return;
    }
    const wrap = document.getElementById('otaProgressWrap');
    const fill = document.getElementById('otaProgressFill');
    wrap.classList.remove('hidden');
    const form = new FormData();
    form.append('update', file, file.name);
    const xhr = new XMLHttpRequest();
    xhr.open('POST', `${base}/api/ota`);
    xhr.upload.onprogress = (e) => {
      if (e.lengthComputable) {
        const pct = Math.round((e.loaded / e.total) * 100);
        fill.style.width = `${pct}%`;
        statusEl.textContent = `Uploading OTA firmware… ${pct}%`;
      }
    };
    xhr.onload = () => {
      statusEl.textContent = xhr.status === 200
        ? 'OTA complete! ESP32-S3 is rebooting into new firmware…'
        : `OTA error (${xhr.status})`;
    };
    xhr.onerror = () => { statusEl.textContent = 'Network error during OTA upload.'; };
    xhr.send(form);
  };

  // Local physics simulation tick when testing offline without ESP32 attached
  setInterval(() => {
    if (liveConnected) return;
    state.diagnostics.uptimeSec += 1;
    if (!state.power) {
      state.operating = false;
      state.compressorFreqHz = 0;
    } else {
      const diff = state.targetTempC - state.roomTempC;
      if (state.mode === 'heat') {
        state.operating = diff > 0.15;
        state.compressorFreqHz = state.operating ? Math.min(76, Math.max(24, Math.round(28 + diff * 18))) : 0;
        if (state.operating) state.roomTempC = +(state.roomTempC + 0.03).toFixed(2);
      } else if (state.mode === 'cool' || state.mode === 'dry') {
        state.operating = diff < -0.15;
        state.compressorFreqHz = state.operating ? Math.min(76, Math.max(24, Math.round(28 - diff * 18))) : 0;
        if (state.operating) state.roomTempC = +(state.roomTempC - 0.03).toFixed(2);
      } else {
        state.operating = Math.abs(diff) > 0.2;
        state.compressorFreqHz = state.operating ? 38 : 0;
      }
      state.diagnostics.rxPackets += 1;
      state.diagnostics.txPackets += 1;
    }

    // 6-Room Thermal Physics + Auto Multi-Zone Hysteresis + Sequential 1-Servo Simulator!
    if (state.zones) {
      if (state.power && state.operating) {
        const dir = (state.mode === 'cool' || state.mode === 'dry') ? -1 : 1;
        state.zones.forEach((z) => {
          const s = (state.sensors || []).find((x) => x.mac === z.sensorMac);
          if (!s) return;
          if (z.actualPct > 0) {
            s.temperatureC = +(s.temperatureC + dir * 0.08 * (z.actualPct / 100)).toFixed(2);
          } else {
            // Closed grille gently drifts back toward 19.5C (winter) or 26.0C (summer)
            const amb = dir > 0 ? 19.5 : 26.0;
            s.temperatureC = +(s.temperatureC + (amb - s.temperatureC) * 0.008).toFixed(2);
          }
        });
      }
      if (state.autoZoningEnabled) evaluateLocalAutoZoning();

      state.zones.forEach((z) => { z.moving = false; });
      let pick = state.zones.find((z) => !z.jammed && (z.effectivePct - z.actualPct) >= 5);
      if (!pick) pick = state.zones.find((z) => !z.jammed && (z.effectivePct - z.actualPct) <= -5);
      if (pick) {
        pick.moving = true;
        const step = Math.min(50, Math.abs(pick.effectivePct - pick.actualPct));
        pick.actualPct += pick.effectivePct > pick.actualPct ? step : -step;
        if (pick.actualPct === pick.effectivePct) pick.moving = false;
      }
    }
    render();
  }, 1200);

  if ('serviceWorker' in navigator && location.protocol.startsWith('http')) {
    navigator.serviceWorker.register('./sw.js').catch(() => {});
  }

  render();
  connectWebSocket();
})();
