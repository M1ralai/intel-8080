/* Intel 8080A Clock-Edge Hardware Simulator Frontend
 * Drives web/8080.wasm, updates the interactive SVG micro-architecture diagram,
 * renders the 64-edge logic analyzer waveform, and supports time-travel rewind. */

(() => {
  'use strict';

  const EDGE_NAMES = ['Φ1 RISE ↑', 'Φ1 FALL ↓', 'Φ2 RISE ↑', 'Φ2 FALL ↓'];
  const CYCLE_NAMES = [
    'FETCH (M1)', 'MEM READ', 'MEM WRITE', 'STACK READ', 'STACK WRITE',
    'INPUT', 'OUTPUT', 'INTERRUPT', 'INTERNAL', 'HALT (TWH)'
  ];
  const ALU_NAMES = [
    'ADD', 'ADC', 'SUB', 'SBB', 'AND', 'XOR', 'OR', 'CMP',
    'INR', 'DCR', 'DAA', 'RLC', 'RRC', 'RAL', 'RAR'
  ];
  const EVENT_NAMES = ['READ', 'WRITE', 'INSTRUCTION', 'RESET'];

  /* Speed presets: edges per second */
  const SPEED_PRESETS = [
    { label: '2 edge/s (Ultra Slow)', edgesPerFrame: 1, intervalMs: 500 },
    { label: '4 edge/s (1 T/s)', edgesPerFrame: 1, intervalMs: 250 },
    { label: '16 edge/s (1 Instr/s)', edgesPerFrame: 1, intervalMs: 62 },
    { label: '60 edge/s', edgesPerFrame: 1, intervalMs: 16 },
    { label: '600 edge/s', edgesPerFrame: 10, intervalMs: 16 },
    { label: '30K edge/s', edgesPerFrame: 500, intervalMs: 16 },
    { label: '2 MHz Turbo', edgesPerFrame: 135000, intervalMs: 16 }
  ];

  /* Built-in micro-experiments that showcase edge-level hardware behavior */
  const PRESET_PROGRAMS = {
    demo_bcd: {
      title: 'BCD Arithmetic + Delayed ALU Commit + RAM Store',
      desc: '0000: MVI A,29h | 0002: ADI 13h (delayed commit on next T2!) | 0004: DAA | 0005: STA 2000h | 0008: LXI H,2000h | 000B: INR M | 000C: MOV B,M | 000D: HLT',
      bytes: [
        0x3e, 0x29,             // MVI A, 29h
        0xc6, 0x13,             // ADI 13h     -> ALU computes 3Ch, commits to A on M1 T2 of DAA
        0x27,                   // DAA         -> adjusts 3Ch to 42h BCD
        0x32, 0x00, 0x20,       // STA 2000h   -> writes 42h to RAM[0x2000] on T3/T1 Φ1↑
        0x21, 0x00, 0x20,       // LXI H, 2000h
        0x34,                   // INR M       -> reads 42h, increments to 43h, writes back
        0x46,                   // MOV B, M
        0x76                    // HLT         -> floats buses to High-Z in TWH
      ]
    },
    demo_stack_dad: {
      title: 'Stack, XTHL, XCHG & DAD T1/T2/T3 Internal Microcycles',
      desc: '0000: LXI SP,8000h | 0003: LXI H,1234h | 0006: PUSH H | 0007: LXI H,5678h | 000A: XTHL | 000B: POP D | 000C: XCHG | 000D: DAD D (watch M2/M3 INTERNAL cycles) | 000E: HLT',
      bytes: [
        0x31, 0x00, 0x80,       // LXI SP, 8000h
        0x21, 0x34, 0x12,       // LXI H, 1234h
        0xe5,                   // PUSH H
        0x21, 0x78, 0x56,       // LXI H, 5678h
        0xe3,                   // XTHL (5-cycle stack exchange)
        0xd1,                   // POP D
        0xeb,                   // XCHG
        0x19,                   // DAD D (2 internal 3T cycles: low ADD then high ADC)
        0x76                    // HLT
      ]
    },
    demo_io_conflict: {
      title: 'External I/O Port Input & Tri-State Bus Contention (X-Bit Propagation)',
      desc: '0000: IN 03h (two drivers collide on D0 -> bit 0 becomes X!) | 0002: ANI FEh (X & 0 = 0 recovers known bit!) | 0004: OUT 04h | 0006: HLT',
      bytes: [
        0xdb, 0x03,             // IN 03h      -> external drivers collide on bit 0 -> A has X in bit 0
        0xd3, 0x04,             // OUT 04h     -> outputs A (with unknown bit 0 = X) to port 04h
        0xe6, 0xfe,             // ANI 0FEh    -> boolean identity X AND 0 = 0 clears unknown bit 0!
        0xd3, 0x05,             // OUT 05h     -> outputs fully known byte to port 05h
        0x76                    // HLT
      ],
      forceConflictOnIn: true
    },
    demo_x_branch: {
      title: 'Indeterminate (X) Condition Flag Branch Fault (Atomic Rollback)',
      desc: 'At power-on/RESET, Z flag is unknown (X). Executing JZ 0000h at M1·T4 triggers MACHINE_INDETERMINATE and rolls back the edge cleanly.',
      bytes: [
        0xca, 0x00, 0x00,       // JZ 0000h    -> Z flag is X after reset -> fails atomically at M1 T4!
        0x76
      ]
    },
    demo_rom_fault: {
      title: 'Atomic Write Fault on Read-Only ROM (Caught at T3 Φ1↑ before !WR drops)',
      desc: '0000: MVI A,99h | 0002: STA 0000h (attempts to overwrite ROM at 0x0000 -> caught at T3 Φ1↑ with wr_n still HIGH)',
      bytes: [
        0x3e, 0x99,             // MVI A, 99h
        0x32, 0x00, 0x00,       // STA 0000h   -> address 0x0000 is MACHINE_ROM -> MACHINE_READ_ONLY at T3 Φ1↑
        0x76
      ]
    },
    demo_interrupt: {
      title: 'EI One-Instruction Holdoff + HALT + External RST 7 (0xFF) Interrupt',
      desc: '0000: LXI SP,8000h | 0003: EI | 0004: NOP (holdoff) | 0005: HLT -> toggle INT Request ON to wake CPU into 0038h ISR!',
      bytes: (() => {
        const rom = new Array(64).fill(0x00);
        rom[0] = 0x31; rom[1] = 0x00; rom[2] = 0x80; // LXI SP, 8000h
        rom[3] = 0xfb;                               // EI
        rom[4] = 0x00;                               // NOP
        rom[5] = 0x76;                               // HLT
        rom[0x38] = 0x3e; rom[0x39] = 0x7f;          // 0038h ISR: MVI A, 7Fh
        rom[0x3a] = 0xd3; rom[0x3b] = 0xfe;          // OUT 0FEh
        rom[0x3c] = 0x76;                            // HLT
        return rom;
      })()
    }
  };

  /* 256-entry 8080 mnemonic table for live disassembly */
  const MNEMONICS = [
    'NOP','LXI B,d16','STAX B','INX B','INR B','DCR B','MVI B,d8','RLC',
    '*NOP','DAD B','LDAX B','DCX B','INR C','DCR C','MVI C,d8','RRC',
    '*NOP','LXI D,d16','STAX D','INX D','INR D','DCR D','MVI D,d8','RAL',
    '*NOP','DAD D','LDAX D','DCX D','INR E','DCR E','MVI E,d8','RAR',
    '*NOP','LXI H,d16','SHLD a16','INX H','INR H','DCR H','MVI H,d8','DAA',
    '*NOP','DAD H','LHLD a16','DCX H','INR L','DCR L','MVI L,d8','CMA',
    '*NOP','LXI SP,d16','STA a16','INX SP','INR M','DCR M','MVI M,d8','STC',
    '*NOP','DAD SP','LDA a16','DCX SP','INR A','DCR A','MVI A,d8','CMC',
    'MOV B,B','MOV B,C','MOV B,D','MOV B,E','MOV B,H','MOV B,L','MOV B,M','MOV B,A',
    'MOV C,B','MOV C,C','MOV C,D','MOV C,E','MOV C,H','MOV C,L','MOV C,M','MOV C,A',
    'MOV D,B','MOV D,C','MOV D,D','MOV D,E','MOV D,H','MOV D,L','MOV D,M','MOV D,A',
    'MOV E,B','MOV E,C','MOV E,D','MOV E,E','MOV E,H','MOV E,L','MOV E,M','MOV E,A',
    'MOV H,B','MOV H,C','MOV H,D','MOV H,E','MOV H,H','MOV H,L','MOV H,M','MOV H,A',
    'MOV L,B','MOV L,C','MOV L,D','MOV L,E','MOV L,H','MOV L,L','MOV L,M','MOV L,A',
    'MOV M,B','MOV M,C','MOV M,D','MOV M,E','MOV M,H','MOV M,L','HLT','MOV M,A',
    'MOV A,B','MOV A,C','MOV A,D','MOV A,E','MOV A,H','MOV A,L','MOV A,M','MOV A,A',
    'ADD B','ADD C','ADD D','ADD E','ADD H','ADD L','ADD M','ADD A',
    'ADC B','ADC C','ADC D','ADC E','ADC H','ADC L','ADC M','ADC A',
    'SUB B','SUB C','SUB D','SUB E','SUB H','SUB L','SUB M','SUB A',
    'SBB B','SBB C','SBB D','SBB E','SBB H','SBB L','SBB M','SBB A',
    'ANA B','ANA C','ANA D','ANA E','ANA H','ANA L','ANA M','ANA A',
    'XRA B','XRA C','XRA D','XRA E','XRA H','XRA L','XRA M','XRA A',
    'ORA B','ORA C','ORA D','ORA E','ORA H','ORA L','ORA M','ORA A',
    'CMP B','CMP C','CMP D','CMP E','CMP H','CMP L','CMP M','CMP A',
    'RNZ','POP B','JNZ a16','JMP a16','CNZ a16','PUSH B','ADI d8','RST 0',
    'RZ','RET','JZ a16','*JMP a16','CZ a16','CALL a16','ACI d8','RST 1',
    'RNC','POP D','JNC a16','OUT d8','CNC a16','PUSH D','SUI d8','RST 2',
    'RC','*RET','JC a16','IN d8','CC a16','*CALL a16','SBI d8','RST 3',
    'RPO','POP H','JPO a16','XTHL','CPO a16','PUSH H','ANI d8','RST 4',
    'RPE','PCHL','JPE a16','XCHG','CPE a16','*CALL a16','XRI d8','RST 5',
    'RP','POP PSW','JP a16','DI','CP a16','PUSH PSW','ORI d8','RST 6',
    'RM','SPHL','JM a16','EI','CM a16','*CALL a16','CPI d8','RST 7'
  ];

  let wasm = null;
  let memU8 = null;
  let playing = false;
  let playTimer = null;
  let speedIdx = 2;
  let followPc = true;
  let memBaseAddr = 0x0000;

  /* External pin state controlled by user toggles */
  const pinState = { reset: 0, ready: 1, hold: 0, interrupt: 0 };

  /* Waveform history (up to 64 samples) */
  const MAX_WAVE = 64;
  let waveHistory = [];

  /* Unpack (known << 16) | bits */
  function unpack(packed) {
    return {
      bits: packed & 0xFFFF,
      known: (packed >>> 16) & 0xFFFF
    };
  }

  /* Format an 8-bit value with unknown mask ('X' for unknown nibbles/bits) */
  function fmtHex8(v) {
    if ((v.known & 0xFF) === 0xFF) {
      return (v.bits & 0xFF).toString(16).toUpperCase().padStart(2, '0');
    }
    const hiKnown = (v.known & 0xF0) === 0xF0;
    const loKnown = (v.known & 0x0F) === 0x0F;
    const hi = hiKnown ? ((v.bits >>> 4) & 0xF).toString(16).toUpperCase() : 'X';
    const lo = loKnown ? (v.bits & 0xF).toString(16).toUpperCase() : 'X';
    return hi + lo;
  }

  function fmtHex16(v) {
    let s = '';
    for (let shift = 12; shift >= 0; shift -= 4) {
      const m = (v.known >>> shift) & 0xF;
      const b = (v.bits >>> shift) & 0xF;
      s += (m === 0xF) ? b.toString(16).toUpperCase() : 'X';
    }
    return s;
  }

  function fmtBits8(v, driveMask = 0xFF, conflictMask = 0) {
    let s = '';
    for (let i = 7; i >= 0; --i) {
      const bitMask = 1 << i;
      if (conflictMask & bitMask) s += '!';
      else if (!(driveMask & bitMask)) s += 'Z';
      else if (!(v.known & bitMask)) s += 'X';
      else s += (v.bits & bitMask) ? '1' : '0';
    }
    return s;
  }

  function readCString(ptr) {
    if (!ptr || !memU8) return '';
    let end = ptr;
    while (memU8[end] !== 0 && end - ptr < 16384) ++end;
    return new TextDecoder().decode(memU8.subarray(ptr, end));
  }

  /* Apply external device drivers before each edge according to lab settings */
  function syncExternalDrivers() {
    if (!wasm) return;
    wasm.wasm_set_pins(pinState.reset, pinState.ready, pinState.hold, pinState.interrupt);

    const modeEl = document.getElementById('dev1-mode');
    const byteEl = document.getElementById('dev1-byte');
    const presetKey = document.getElementById('preset-select').value;
    const mode = modeEl.value;
    const byteVal = parseInt(byteEl.value, 16) || 0;

    const pins = wasm.wasm_get_pins();
    const dbin = (pins & 2) !== 0;
    const cycle = wasm.wasm_get_cycle_kind();

    /* Default: release all devices */
    wasm.wasm_set_device_driver(0, 0, 0xFF, 0);
    wasm.wasm_set_device_driver(1, 0, 0xFF, 0);

    if (mode === 'z') {
      return;
    }
    if (mode === 'conflict' || (PRESET_PROGRAMS[presetKey]?.forceConflictOnIn && cycle === 5 && dbin)) {
      /* Device 1 drives 0xA5, Device 2 drives 0xA4 -> Bit 0 collides! */
      wasm.wasm_set_device_driver(0, 0xA5, 0xFF, 0xFF);
      wasm.wasm_set_device_driver(1, 0xA4, 0xFF, 0xFF);
      return;
    }
    if (mode === 'force') {
      wasm.wasm_set_device_driver(0, byteVal, 0xFF, 0xFF);
      return;
    }
    /* Auto mode: drive only when CPU requests INPUT (cycle 5) or INTERRUPT (cycle 7) with DBIN=1 */
    if (dbin && (cycle === 5 || cycle === 7)) {
      wasm.wasm_set_device_driver(0, byteVal, 0xFF, 0xFF);
    }
  }

  function captureWaveSample() {
    const pins = wasm.wasm_get_pins();
    const abus = unpack(wasm.wasm_get_addr_bus_val());
    const abusMeta = wasm.wasm_get_addr_bus_meta();
    const dbus = unpack(wasm.wasm_get_data_bus_val());
    const dbusMeta = wasm.wasm_get_data_bus_meta();

    waveHistory.push({
      edgeCount: wasm.wasm_get_edges_low(),
      phi1: wasm.wasm_get_phi1(),
      phi2: wasm.wasm_get_phi2(),
      sync: (pins & 1) ? 1 : 0,
      dbin: (pins & 2) ? 1 : 0,
      wr_n: (pins & 4) ? 1 : 0,
      wait: (pins & 8) ? 1 : 0,
      hlda: (pins & 16) ? 1 : 0,
      tstate: wasm.wasm_get_tstate(),
      cycle: wasm.wasm_get_cycle_kind(),
      addrStr: (abusMeta & 0xFFFF) ? fmtHex16(abus) : 'ZZZZ',
      dataStr: (dbusMeta & 0xFF) ? fmtHex8(dbus) : 'ZZ',
      conflict: (dbusMeta >>> 16) !== 0
    });
    if (waveHistory.length > MAX_WAVE) waveHistory.shift();
  }

  function stepEdge() {
    syncExternalDrivers();
    const err = wasm.wasm_step_edge();
    syncExternalDrivers();
    captureWaveSample();
    renderAll();
    if (err !== 0 && playing) togglePlay(false);
    return err;
  }

  function stepBack() {
    if (wasm.wasm_get_history_count() === 0) return;
    wasm.wasm_step_back();
    if (waveHistory.length > 1) waveHistory.pop();
    renderAll();
  }

  /* Render Waveform Canvas */
  function renderWaveform() {
    const canvas = document.getElementById('waveform');
    const ctx = canvas.getContext('2d');
    const W = canvas.width;
    const H = canvas.height;
    ctx.clearRect(0, 0, W, H);

    const signals = [
      { key: 'phi1', label: 'Φ1 CLK', color: '#38bdf8' },
      { key: 'phi2', label: 'Φ2 CLK', color: '#22d3ee' },
      { key: 'sync', label: 'SYNC',   color: '#a78bfa' },
      { key: 'dbin', label: 'DBIN',   color: '#34d399' },
      { key: 'wr_n', label: '!WR',    color: '#fbbf24' },
      { key: 'wait', label: 'WAIT',   color: '#f87171' },
      { key: 'hlda', label: 'HLDA',   color: '#fb923c' }
    ];

    const leftPad = 72;
    const rowH = 24;
    const n = waveHistory.length;
    const stepW = (W - leftPad - 12) / MAX_WAVE;

    ctx.font = '10px "JetBrains Mono", monospace';
    /* Draw vertical grid lines */
    for (let i = 0; i <= MAX_WAVE; ++i) {
      const x = leftPad + i * stepW;
      ctx.strokeStyle = (i % 4 === 0) ? '#1e293b' : '#0f1623';
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, H);
      ctx.stroke();
    }

    signals.forEach((sig, idx) => {
      const yTop = 10 + idx * rowH;
      const yLow = yTop + 15;
      const yHigh = yTop + 3;

      ctx.fillStyle = '#94a3b8';
      ctx.fillText(sig.label, 8, yLow - 2);

      if (n === 0) return;
      ctx.strokeStyle = sig.color;
      ctx.lineWidth = 1.8;
      ctx.beginPath();

      for (let i = 0; i < n; ++i) {
        const x0 = leftPad + i * stepW;
        const x1 = x0 + stepW;
        const val = waveHistory[i][sig.key];
        const y = val ? yHigh : yLow;

        if (i === 0) {
          ctx.moveTo(x0, y);
        } else {
          const prevVal = waveHistory[i - 1][sig.key];
          const prevY = prevVal ? yHigh : yLow;
          if (prevY !== y) ctx.lineTo(x0, y);
        }
        ctx.lineTo(x1, y);
      }
      ctx.stroke();
    });

    /* Draw T-state and Data Bus values along the bottom two tracks */
    const yT = 188;
    const yBus = 212;
    ctx.fillStyle = '#94a3b8';
    ctx.fillText('T-STATE', 8, yT);
    ctx.fillText('DATA BUS', 8, yBus);

    for (let i = 0; i < n; ++i) {
      const x = leftPad + i * stepW;
      const sample = waveHistory[i];
      if (i % 2 === 0) {
        ctx.fillStyle = sample.tstate === 0 ? '#f87171' : '#e2e8f0';
        ctx.fillText(sample.tstate === 0 ? 'TW' : `T${sample.tstate}`, x + 1, yT);

        ctx.fillStyle = sample.conflict ? '#f87171' : (sample.dataStr === 'ZZ' ? '#64748b' : '#22d3ee');
        ctx.fillText(sample.dataStr, x + 1, yBus);
      }
    }
  }

  /* Update SVG diagram, registers, flags, memory view, and telemetry */
  function renderAll() {
    if (!wasm) return;

    const edges = wasm.wasm_get_edges_low();
    const tstates = wasm.wasm_get_tstates_low();
    const timeNs = wasm.wasm_get_time_ns_low();
    const insts = wasm.wasm_get_inst_low();
    const nextEdge = wasm.wasm_get_next_edge();
    const phi1 = wasm.wasm_get_phi1();
    const phi2 = wasm.wasm_get_phi2();
    const tstate = wasm.wasm_get_tstate();
    const cycleIdx = wasm.wasm_get_cycle_index();
    const cycleKind = wasm.wasm_get_cycle_kind();
    const lastErr = wasm.wasm_get_last_error();

    const pins = wasm.wasm_get_pins();
    const sync = (pins & 1) !== 0;
    const dbin = (pins & 2) !== 0;
    const wr_n = (pins & 4) !== 0;
    const wait = (pins & 8) !== 0;
    const hlda = (pins & 16) !== 0;
    const inte = (pins & 32) !== 0;
    const halted = (pins & 64) !== 0;
    const rstAct = (pins & 128) !== 0;
    const statusByte = (pins >>> 8) & 0xFF;

    const opInfo = wasm.wasm_get_opcode_info();
    const opKnown = (opInfo >>> 8) & 1;
    const opcode = opInfo & 0xFF;

    /* 1. Telemetry Ribbon */
    document.getElementById('tel-edge').textContent = EDGE_NAMES[nextEdge] || 'Φ1 RISE';
    document.getElementById('tel-phases').textContent = `Φ1=${phi1} · Φ2=${phi2}`;
    const tLabel = tstate === 0 ? 'TW (WAIT)' : `T${tstate}`;
    document.getElementById('tel-mcycle').textContent = `M${cycleIdx + 1} (${CYCLE_NAMES[cycleKind]}) · ${tLabel}`;
    document.getElementById('tel-opcode').textContent = opKnown
      ? `0x${opcode.toString(16).toUpperCase().padStart(2, '0')} · ${MNEMONICS[opcode]}`
      : '-- (awaiting M1·T3)';
    document.getElementById('tel-time').textContent = `${timeNs.toLocaleString()} ns (${(timeNs / 1000).toFixed(2)} µs)`;
    document.getElementById('tel-counts').textContent = `${edges.toLocaleString()} / ${tstates.toLocaleString()} / ${insts.toLocaleString()}`;

    const errCard = document.getElementById('tel-error-card');
    const errVal = document.getElementById('tel-error');
    if (lastErr === 0) {
      errCard.classList.remove('error-active');
      errVal.textContent = halted ? 'HALTED (TWH)' : 'OK (ATOMIC)';
    } else {
      errCard.classList.add('error-active');
      errVal.textContent = readCString(wasm.wasm_get_error_str(lastErr)).toUpperCase();
    }

    /* 2. Internal Bus & Registers */
    const regA = unpack(wasm.wasm_get_reg_a());
    const regB = unpack(wasm.wasm_get_reg_b());
    const regC = unpack(wasm.wasm_get_reg_c());
    const regD = unpack(wasm.wasm_get_reg_d());
    const regE = unpack(wasm.wasm_get_reg_e());
    const regH = unpack(wasm.wasm_get_reg_h());
    const regL = unpack(wasm.wasm_get_reg_l());
    const regF = unpack(wasm.wasm_get_reg_flags());
    const regPC = unpack(wasm.wasm_get_reg_pc());
    const regSP = unpack(wasm.wasm_get_reg_sp());
    const regIR = unpack(wasm.wasm_get_reg_ir());
    const regTMP = unpack(wasm.wasm_get_reg_temp());
    const regWZ = unpack(wasm.wasm_get_reg_wz());
    const ibus = unpack(wasm.wasm_get_internal_bus());

    const aluL = unpack(wasm.wasm_get_alu_left());
    const aluR = unpack(wasm.wasm_get_alu_right());
    const aluRes = unpack(wasm.wasm_get_alu_result());
    const aluInfo = wasm.wasm_get_alu_info();
    const aluActive = (aluInfo >>> 8) & 1;
    const aluOp = aluInfo & 0xFF;

    document.getElementById('svg-ibus-val').textContent = `0x${fmtHex8(ibus)}`;
    document.getElementById('svg-ibus-bits').textContent = `[${fmtBits8(ibus)}]`;

    document.getElementById('svg-ir-val').textContent = `0x${fmtHex8(regIR)}`;
    document.getElementById('svg-ir-bits').textContent = fmtBits8(regIR);
    document.getElementById('svg-dec-mnem').textContent = opKnown ? MNEMONICS[opcode] : 'FETCHING...';
    document.getElementById('svg-dec-meta').textContent = `M${cycleIdx + 1} · ${tLabel} · ${CYCLE_NAMES[cycleKind]}`;
    document.getElementById('svg-dec-status').textContent = `STATUS: 0x${statusByte.toString(16).toUpperCase().padStart(2, '0')}`;

    document.getElementById('svg-a-val').textContent = `0x${fmtHex8(regA)}`;
    document.getElementById('svg-a-bits').textContent = fmtBits8(regA);
    document.getElementById('svg-act-val').textContent = `ACT (Left): 0x${fmtHex8(aluL)}`;

    document.getElementById('svg-tmp-val').textContent = `0x${fmtHex8(regTMP)}`;
    document.getElementById('svg-tmp-bits').textContent = fmtBits8(regTMP);
    document.getElementById('svg-alur-val').textContent = `ALU Right: 0x${fmtHex8(aluR)}`;

    document.getElementById('svg-alu-op').textContent = aluActive ? `OP: ${ALU_NAMES[aluOp] || aluOp}` : 'ALU: IDLE';
    document.getElementById('svg-alu-res').textContent = `RES: 0x${fmtHex8(aluRes)}`;
    document.getElementById('svg-alu-bits').textContent = `OUT: ${fmtBits8(aluRes)} (${aluActive ? 'ACTIVE THIS T-STATE' : 'LATCHED'})`;

    /* Flags S Z 0 AC 0 P 1 CY */
    document.getElementById('svg-flg-val').textContent = `0x${fmtHex8(regF)}`;
    const fBits = fmtBits8(regF).split('').join(' ');
    document.getElementById('svg-flg-str').textContent = fBits;
    document.getElementById('svg-inte-str').textContent = `INTE: ${inte ? '1 (ENABLED)' : '0 (DISABLED)'}`;
    document.getElementById('svg-hlt-str').textContent = `HALT: ${halted ? 1 : 0} · WAIT: ${wait ? 1 : 0}`;

    /* Register Array */
    document.getElementById('svg-reg-wz').textContent = `0x${fmtHex16(regWZ)}`;
    document.getElementById('svg-reg-bc').textContent = `${fmtHex8(regB)} : ${fmtHex8(regC)}`;
    document.getElementById('svg-reg-de').textContent = `${fmtHex8(regD)} : ${fmtHex8(regE)}`;
    document.getElementById('svg-reg-hl').textContent = `${fmtHex8(regH)} : ${fmtHex8(regL)}`;
    document.getElementById('svg-reg-sp').textContent = `0x${fmtHex16(regSP)}`;
    document.getElementById('svg-reg-pc').textContent = `0x${fmtHex16(regPC)}`;

    /* Timing & Pins Box */
    document.getElementById('svg-pin-phi').textContent  = `Φ1: ${phi1}       Φ2: ${phi2}`;
    document.getElementById('svg-pin-sync').textContent = `SYNC:  ${sync ? '1 (STATUS)' : '0'}`;
    document.getElementById('svg-pin-dbin').textContent = `DBIN:  ${dbin ? '1 (INPUT)' : '0'}`;
    document.getElementById('svg-pin-wr').textContent   = `!WR:   ${wr_n ? '1 (HIGH)' : '0 (LOW/WRITE!)'}`;
    document.getElementById('svg-pin-wait').textContent = `WAIT:  ${wait ? '1 (TW)' : '0'}`;
    document.getElementById('svg-pin-hlda').textContent = `HLDA:  ${hlda ? '1 (BUS FLOAT)' : '0'}`;
    document.getElementById('svg-pin-inte').textContent = `INTE:  ${inte ? '1' : '0'}`;
    document.getElementById('svg-pin-rst').textContent  = `RESET: ${rstAct ? '1 (ACTIVE)' : '0'}`;

    /* External Data & Address Buses */
    const abus = unpack(wasm.wasm_get_addr_bus_val());
    const abusMeta = wasm.wasm_get_addr_bus_meta();
    const abusDrive = abusMeta & 0xFFFF;

    const dbus = unpack(wasm.wasm_get_data_bus_val());
    const dbusMeta = wasm.wasm_get_data_bus_meta();
    const dbusDrive = dbusMeta & 0xFF;
    const dbusConflict = (dbusMeta >>> 16) & 0xFF;
    const dbusDrivers = wasm.wasm_get_data_drivers();

    const dbusValEl = document.getElementById('svg-dbus-val');
    if (dbusConflict) {
      dbusValEl.textContent = `0x${fmtHex8(dbus)} (CONFLICT!)`;
      dbusValEl.setAttribute('class', 'svg-val is-conflict');
    } else if (dbusDrive === 0) {
      dbusValEl.textContent = 'High-Z (FLOAT)';
      dbusValEl.setAttribute('class', 'svg-val is-z');
    } else {
      dbusValEl.textContent = `0x${fmtHex8(dbus)}`;
      dbusValEl.setAttribute('class', (dbus.known & 0xFF) !== 0xFF ? 'svg-val has-x' : 'svg-val');
    }
    document.getElementById('svg-dbus-bits').textContent = `[${fmtBits8(dbus, dbusDrive, dbusConflict)}]`;

    const drvNames = [];
    if (dbusDrivers & 1) drvNames.push('CPU');
    if (dbusDrivers & 2) drvNames.push('MEM');
    for (let d = 0; d < 16; ++d) if (dbusDrivers & (1 << (d + 2))) drvNames.push(`DEV#${d + 1}`);
    document.getElementById('svg-dbus-drv').textContent =
      `DRIVERS: ${drvNames.length ? drvNames.join('+') : 'NONE (Z)'} · CONFLICT: 0x${dbusConflict.toString(16).toUpperCase().padStart(2, '0')}`;

    const abusValEl = document.getElementById('svg-abus-val');
    if (abusDrive === 0) {
      abusValEl.textContent = 'High-Z (FLOAT)';
      abusValEl.setAttribute('class', 'svg-val is-z');
      document.getElementById('svg-abus-drv').textContent = 'STATE: HIGH-IMPEDANCE (Z)';
    } else {
      abusValEl.textContent = `0x${fmtHex16(abus)}`;
      abusValEl.setAttribute('class', 'svg-val');
      document.getElementById('svg-abus-drv').textContent = `STATE: DRIVEN (${CYCLE_NAMES[cycleKind]})`;
    }

    /* Highlight active SVG boxes and bus lines */
    const setBoxState = (id, state) => {
      const el = document.getElementById(id);
      el.setAttribute('class', 'hw-box' + (state ? ` ${state}` : ''));
    };
    setBoxState('rect-ir', (cycleKind === 0 && dbin) ? 'active-read' : (tstate === 1 && sync ? 'active-read' : ''));
    setBoxState('rect-alu', aluActive ? 'active-write' : '');
    setBoxState('rect-acc', (aluActive || (tstate === 2 && cycleIdx === 0)) ? 'active-read' : '');
    setBoxState('rect-tmp', (dbin || aluActive) ? 'active-read' : '');
    setBoxState('rect-flags', (regF.known & 0xD5) !== 0xD5 ? 'active-x' : '');
    setBoxState('rect-regs', (tstate === 1 || tstate === 2 || tstate === 5) ? 'active-read' : '');
    setBoxState('rect-dbuf', dbusConflict ? 'active-conflict' : (!wr_n ? 'active-write' : (dbusDrive ? 'active-read' : '')));
    setBoxState('rect-abuf', abusDrive ? 'active-read' : '');
    setBoxState('rect-mem', !wr_n ? 'active-write' : (dbin ? 'active-read' : ''));

    const extDbusLine = document.getElementById('svg-ext-dbus');
    extDbusLine.setAttribute('class', 'bus-line ' + (
      dbusConflict ? 'conflict' : (dbusDrive === 0 ? 'floating' : (!wr_n ? 'driven-write' : 'driven'))
    ));
    const extAbusLine = document.getElementById('svg-ext-abus');
    extAbusLine.setAttribute('class', 'bus-line ' + (abusDrive === 0 ? 'floating' : 'driven'));

    /* Target Memory Readout on Bottom Node */
    if (abusDrive && (abus.known & 0xFFFF) === 0xFFFF) {
      const cell = unpack(wasm.wasm_peek_memory(abus.bits));
      document.getElementById('svg-mem-target').textContent =
        `ADDR [0x${fmtHex16(abus)}] = 0x${fmtHex8(cell)}`;
    } else {
      document.getElementById('svg-mem-target').textContent = 'BUS FLOATING (Z)';
    }

    /* Status Word 8-bit LEDs */
    for (let b = 0; b < 8; ++b) {
      const sbEl = document.getElementById(`sb-${b}`);
      if (statusByte & (1 << b)) sbEl.classList.add('on');
      else sbEl.classList.remove('on');
    }

    /* Undo button state */
    const histCount = wasm.wasm_get_history_count();
    document.getElementById('btn-back').disabled = histCount === 0;
    document.getElementById('wave-cursor-info').textContent = `Hardware Undo History: ${histCount} / 1024 edges`;

    /* Events List */
    const evCount = wasm.wasm_get_event_count();
    document.getElementById('event-count-badge').textContent = `${evCount} event${evCount === 1 ? '' : 's'}`;
    const evList = document.getElementById('event-list');
    if (evCount === 0) {
      evList.innerHTML = '<div style="color:var(--muted)">No bus events on this clock edge.</div>';
    } else {
      let html = '';
      for (let i = 0; i < evCount; ++i) {
        const meta = wasm.wasm_get_event_meta(i);
        const kind = meta & 0xFF;
        const cyc = (meta >>> 8) & 0xFF;
        const dev = (meta >>> 16) & 0xFFFF;
        const eAddr = unpack(wasm.wasm_get_event_addr(i));
        const eData = unpack(wasm.wasm_get_event_data(i));
        html += `<div class="event-item">
          <span><b>${EVENT_NAMES[kind]}</b> (${CYCLE_NAMES[cyc]})</span>
          <span>Addr: 0x${fmtHex16(eAddr)} · Data: 0x${fmtHex8(eData)}${dev ? ` · Dev#${dev}` : ''}</span>
        </div>`;
      }
      evList.innerHTML = html;
    }

    /* Live Memory Hex Grid */
    if (followPc && (regPC.known & 0xFFFF) === 0xFFFF) {
      memBaseAddr = regPC.bits & 0xFFF0;
      document.getElementById('mem-addr-input').value = '0x' + memBaseAddr.toString(16).toUpperCase().padStart(4, '0');
    }
    renderMemoryGrid(regPC.bits);

    /* Console Output */
    const cLen = wasm.wasm_get_console_len();
    if (cLen > 0) {
      const text = readCString(wasm.wasm_get_console_ptr());
      const cEl = document.getElementById('console-out');
      cEl.textContent = text;
      cEl.scrollTop = cEl.scrollHeight;
    }

    renderWaveform();
  }

  function renderMemoryGrid(pcAddr) {
    const grid = document.getElementById('hex-grid');
    let out = '';
    for (let row = 0; row < 8; ++row) {
      const addr = (memBaseAddr + row * 16) & 0xFFFF;
      out += `<span style="color:#64748b">${addr.toString(16).toUpperCase().padStart(4, '0')}:</span> `;
      let ascii = ' ';
      for (let col = 0; col < 16; ++col) {
        const a = (addr + col) & 0xFFFF;
        const raw = wasm.wasm_peek_memory(a);
        if (raw === 0xFFFFFFFF) {
          out += '<span style="color:#475569">--</span> ';
          ascii += '.';
          continue;
        }
        const cell = unpack(raw);
        const hex = fmtHex8(cell);
        const isX = (cell.known & 0xFF) !== 0xFF;
        const isPc = (a === pcAddr);
        const cls = isPc ? 'byte-pc' : (isX ? 'byte-x' : '');
        out += cls ? `<span class="${cls}">${hex}</span> ` : `${hex} `;
        const ch = cell.bits & 0xFF;
        ascii += (!isX && ch >= 32 && ch < 127) ? String.fromCharCode(ch)
                 : (isX ? '?' : '.');
      }
      out += `<span style="color:#64748b">${ascii}</span>\n`;
    }
    grid.innerHTML = out;
  }

  /* Load selected preset or real ROM */
  async function loadSelection() {
    if (!wasm) return;
    togglePlay(false);
    waveHistory = [];

    pinState.reset = 0;
    pinState.ready = 1;
    pinState.hold = 0;
    pinState.interrupt = 0;
    updatePinButtons();

    const sel = document.getElementById('preset-select').value;
    const stagingPtr = wasm.wasm_get_rom_staging_ptr();
    const consoleEl = document.getElementById('console-out');

    if (PRESET_PROGRAMS[sel]) {
      const p = PRESET_PROGRAMS[sel];
      for (let i = 0; i < p.bytes.length; ++i) {
        memU8[stagingPtr + i] = p.bytes[i];
      }
      wasm.wasm_init_program(p.bytes.length, 1);
      consoleEl.textContent = `[Loaded Micro-Experiment] ${p.title}\n${p.desc}\n\nClick "⚡ +1 Edge" or "▶ Play" to trace clock edges.`;
      followPc = true;
      captureWaveSample();
      renderAll();
      return;
    }

    /* Real CP/M .COM ROMs from ../roms/ */
    const romMap = {
      rom_8080pre: '../roms/8080PRE.COM',
      rom_tst8080: '../roms/TST8080.COM',
      rom_cputest: '../roms/CPUTEST.COM',
      rom_8080exm: '../roms/8080EXM.COM'
    };
    const url = romMap[sel];
    if (!url) return;

    consoleEl.textContent = `Fetching ${url} and running 8080 bootloader copy to 0x0100...`;
    try {
      const resp = await fetch(url);
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const buf = new Uint8Array(await resp.arrayBuffer());
      memU8.set(buf, stagingPtr);
      wasm.wasm_init_cpm(buf.length, 1);
      consoleEl.textContent = `[Loaded ${url} (${buf.length} bytes at 0x0100)]\nBootloader copy completed. Set Speed to "2 MHz Turbo" and click "▶ Play", or step edge-by-edge!\n---\n`;
      followPc = true;
      captureWaveSample();
      renderAll();
    } catch (e) {
      consoleEl.textContent = `Failed to fetch ${url}: ${e.message}`;
    }
  }

  function updatePinButtons() {
    const setBtn = (id, pillId, val, onClass, textOn, textOff) => {
      const el = document.getElementById(id);
      const pill = document.getElementById(pillId);
      el.className = 'pin-toggle' + (val ? ` ${onClass}` : '');
      pill.textContent = val ? textOn : textOff;
    };
    setBtn('pin-ready', 'pill-ready', pinState.ready, 'on', '1 (HIGH)', '0 (WAIT!)');
    setBtn('pin-hold',  'pill-hold',  pinState.hold,  'on-warn', '1 (HOLD)', '0 (LOW)');
    setBtn('pin-int',   'pill-int',   pinState.interrupt, 'on-warn', '1 (IRQ!)', '0 (LOW)');
    setBtn('pin-reset', 'pill-reset', pinState.reset, 'on-danger', '1 (RST!)', '0 (LOW)');
  }

  function togglePlay(forceState) {
    playing = (typeof forceState === 'boolean') ? forceState : !playing;
    const btn = document.getElementById('btn-play');
    if (playTimer) {
      clearInterval(playTimer);
      playTimer = null;
    }
    if (playing) {
      btn.textContent = '⏸ Pause';
      btn.classList.add('play-active');
      scheduleLoop();
    } else {
      btn.textContent = '▶ Play';
      btn.classList.remove('play-active');
    }
  }

  function scheduleLoop() {
    if (!playing) return;
    if (playTimer) clearInterval(playTimer);
    const preset = SPEED_PRESETS[speedIdx];
    playTimer = setInterval(() => {
      if (!playing || !wasm) return;
      syncExternalDrivers();
      if (preset.edgesPerFrame === 1) {
        stepEdge();
      } else {
        const err = wasm.wasm_run_edges(preset.edgesPerFrame, 1, 1);
        captureWaveSample();
        renderAll();
        const pins = wasm.wasm_get_pins();
        const halted = (pins & 64) !== 0;
        const atZeroFetch = wasm.wasm_get_cycle_kind() === 0 && (pins & 1) &&
                            (unpack(wasm.wasm_get_addr_bus_val()).bits === 0x0000) &&
                            wasm.wasm_get_inst_low() > 20;
        if (err !== 0 || halted || atZeroFetch) {
          togglePlay(false);
        }
      }
    }, preset.intervalMs);
  }

  /* Wire UI Controls */
  function bindEvents() {
    document.getElementById('preset-select').addEventListener('change', loadSelection);
    document.getElementById('btn-reload').addEventListener('click', loadSelection);

    document.getElementById('btn-back').addEventListener('click', () => { togglePlay(false); stepBack(); });
    document.getElementById('btn-edge').addEventListener('click', () => { togglePlay(false); stepEdge(); });
    document.getElementById('btn-tstate').addEventListener('click', () => {
      togglePlay(false);
      for (let i = 0; i < 4; ++i) {
        syncExternalDrivers();
        if (wasm.wasm_step_edge() !== 0) break;
        captureWaveSample();
        if (wasm.wasm_get_next_edge() === 0) break;
      }
      renderAll();
    });
    document.getElementById('btn-mcycle').addEventListener('click', () => {
      togglePlay(false);
      const startIdx = wasm.wasm_get_cycle_index();
      const startInst = wasm.wasm_get_inst_low();
      for (let i = 0; i < 32; ++i) {
        syncExternalDrivers();
        if (wasm.wasm_step_edge() !== 0) break;
        captureWaveSample();
        if (wasm.wasm_get_pins() & 64) break;
        if ((wasm.wasm_get_cycle_index() !== startIdx || wasm.wasm_get_inst_low() !== startInst) &&
            wasm.wasm_get_tstate() === 1 && wasm.wasm_get_next_edge() === 3) {
          break;
        }
      }
      renderAll();
    });
    document.getElementById('btn-inst').addEventListener('click', () => {
      togglePlay(false);
      const startInst = wasm.wasm_get_inst_low();
      for (let i = 0; i < 80; ++i) {
        syncExternalDrivers();
        if (wasm.wasm_step_edge() !== 0) break;
        captureWaveSample();
        if ((wasm.wasm_get_pins() & 64) || wasm.wasm_get_inst_low() > startInst) break;
      }
      renderAll();
    });

    document.getElementById('btn-play').addEventListener('click', () => togglePlay());

    const slider = document.getElementById('speed-slider');
    const lbl = document.getElementById('speed-label');
    slider.addEventListener('input', () => {
      speedIdx = parseInt(slider.value, 10);
      lbl.textContent = SPEED_PRESETS[speedIdx].label;
      if (playing) scheduleLoop();
    });

    /* Hardware Pin Toggles */
    document.getElementById('pin-ready').addEventListener('click', () => {
      pinState.ready = pinState.ready ? 0 : 1;
      updatePinButtons();
      syncExternalDrivers();
    });
    document.getElementById('pin-hold').addEventListener('click', () => {
      pinState.hold = pinState.hold ? 0 : 1;
      updatePinButtons();
      syncExternalDrivers();
    });
    document.getElementById('pin-int').addEventListener('click', () => {
      pinState.interrupt = pinState.interrupt ? 0 : 1;
      updatePinButtons();
      syncExternalDrivers();
    });
    document.getElementById('pin-reset').addEventListener('click', () => {
      pinState.reset = pinState.reset ? 0 : 1;
      updatePinButtons();
      syncExternalDrivers();
    });

    /* Memory toolbar */
    document.getElementById('mem-addr-input').addEventListener('change', (e) => {
      followPc = false;
      memBaseAddr = (parseInt(e.target.value, 16) || 0) & 0xFFF0;
      renderAll();
    });
    document.getElementById('btn-mem-pc').addEventListener('click', () => {
      followPc = true;
      renderAll();
    });
    document.getElementById('btn-mem-ram').addEventListener('click', () => {
      followPc = false;
      memBaseAddr = 0x2000;
      document.getElementById('mem-addr-input').value = '0x2000';
      renderAll();
    });
    document.getElementById('btn-mem-sp').addEventListener('click', () => {
      followPc = false;
      const sp = unpack(wasm.wasm_get_reg_sp());
      memBaseAddr = ((sp.bits - 16) & 0xFFF0);
      document.getElementById('mem-addr-input').value = '0x' + memBaseAddr.toString(16).toUpperCase().padStart(4, '0');
      renderAll();
    });
    document.getElementById('btn-clear-console').addEventListener('click', () => {
      wasm.wasm_clear_console();
      document.getElementById('console-out').textContent = '';
    });
  }

  /* Boot WebAssembly module */
  async function init() {
    bindEvents();
    const resp = await fetch('8080.wasm');
    const bytes = await resp.arrayBuffer();
    const { instance } = await WebAssembly.instantiate(bytes, {});
    wasm = instance.exports;
    memU8 = new Uint8Array(wasm.memory.buffer);
    await loadSelection();
  }

  init();
})();
