import React, { useState } from 'react';
import { 
  Palette, Layers, CheckCircle2, AlertTriangle, XCircle, Info, 
  Settings, Play, RefreshCw, CheckSquare, Square, ShieldCheck, 
  Cpu, Zap, Eye, Box, Sliders, FileText, ChevronRight
} from 'lucide-react';

interface ColorSlot {
  present: boolean;
  colorID: number;
  red: number;
  green: number;
  blue: number;
  hue: number;
  saturation: number;
  value: number;
}

interface GameObjectItem {
  id: string;
  name: string;
  type: 'block' | 'spike' | 'decoration' | 'trigger';
  selected: boolean;
  primary: ColorSlot;
  secondary?: ColorSlot;
  groupIDs: number[];
  isTrigger: boolean;
  safe: boolean;
}

const INITIAL_OBJECTS: GameObjectItem[] = [
  {
    id: 'obj-1',
    name: 'Blue Static Block',
    type: 'block',
    selected: true,
    primary: { present: true, colorID: 1, red: 50, green: 150, blue: 250, hue: 210, saturation: 0.8, value: 0.98 },
    secondary: { present: true, colorID: 2, red: 30, green: 100, blue: 200, hue: 210, saturation: 0.85, value: 0.78 },
    groupIDs: [],
    isTrigger: false,
    safe: true
  },
  {
    id: 'obj-2',
    name: 'Red Spike Obstacle',
    type: 'spike',
    selected: true,
    primary: { present: true, colorID: 3, red: 255, green: 50, blue: 50, hue: 0, saturation: 0.8, value: 1.0 },
    groupIDs: [],
    isTrigger: false,
    safe: true
  },
  {
    id: 'obj-3',
    name: 'Triggered Pulsing Deco',
    type: 'decoration',
    selected: false,
    primary: { present: true, colorID: 10, red: 100, green: 220, blue: 120, hue: 130, saturation: 0.54, value: 0.86 },
    groupIDs: [5],
    isTrigger: false,
    safe: false
  }
];

export default function App() {
  const [objects, setObjects] = useState<GameObjectItem[]>(INITIAL_OBJECTS);
  const [masterChannel, setMasterChannel] = useState<number>(999);
  const [previewActive, setPreviewActive] = useState<boolean>(false);
  const [report, setReport] = useState<{
    inspected: number;
    supported: number;
    unsupported: number;
    primaryConverted: number;
    secondaryConverted: number;
  } | null>(null);

  const toggleSelect = (id: string) => {
    setObjects(prev => prev.map(o => o.id === id ? { ...o, selected: !o.selected } : o));
  };

  const handleSimplifyClick = () => {
    const selected = objects.filter(o => o.selected);
    const supported = selected.filter(o => o.safe);
    const unsupported = selected.filter(o => !o.safe);

    setReport({
      inspected: selected.length,
      supported: supported.length,
      unsupported: unsupported.length,
      primaryConverted: supported.length,
      secondaryConverted: supported.filter(o => o.secondary?.present).length
    });
    setPreviewActive(true);
  };

  const confirmSimplification = () => {
    setObjects(prev => prev.map(o => {
      if (!o.selected || !o.safe) return o;
      return {
        ...o,
        primary: { ...o.primary, colorID: masterChannel },
        secondary: o.secondary ? { ...o.secondary, colorID: masterChannel } : undefined
      };
    }));
    setPreviewActive(false);
  };

  return (
    <div className="min-h-screen bg-slate-950 text-slate-100 flex flex-col font-sans">
      <header className="bg-slate-900 border-b border-slate-800 px-6 py-4 flex items-center justify-between shadow-md">
        <div className="flex items-center space-x-3">
          <div className="bg-cyan-600 p-2.5 rounded-xl text-white">
            <Palette className="w-6 h-6" />
          </div>
          <div>
            <h1 className="text-xl font-bold tracking-tight text-white">GD Color Simplifier</h1>
            <p className="text-xs text-slate-400">Geometry Dash 2.2091 Geode Mod Web Companion & Color Engine Tester</p>
          </div>
        </div>
        <button
          onClick={handleSimplifyClick}
          className="px-4 py-2 bg-gradient-to-r from-cyan-600 to-blue-600 hover:from-cyan-500 hover:to-blue-500 text-white font-semibold text-sm rounded-xl shadow-lg transition flex items-center space-x-2"
        >
          <Zap className="w-4 h-4" />
          <span>Simplify Colors ({objects.filter(o => o.selected).length})</span>
        </button>
      </header>

      {previewActive && report && (
        <div className="fixed inset-0 bg-slate-950/80 backdrop-blur-sm flex items-center justify-center p-4 z-50">
          <div className="bg-slate-900 border border-slate-800 rounded-2xl p-6 max-w-md w-full shadow-2xl space-y-4">
            <h3 className="text-lg font-bold text-white flex items-center space-x-2">
              <Info className="w-5 h-5 text-cyan-400" />
              <span>Simplify Colors Preview</span>
            </h3>
            <div className="space-y-2 text-sm text-slate-300 bg-slate-950 p-4 rounded-xl border border-slate-800 font-mono">
              <p>Selected Objects: {report.inspected}</p>
              <p>Supported Objects: {report.supported}</p>
              <p>Unsupported / Skipped: {report.unsupported}</p>
              <p>Master Channel ID: {masterChannel}</p>
              <p>Primary Slots Converted: {report.primaryConverted}</p>
              <p>Secondary Slots Converted: {report.secondaryConverted}</p>
            </div>
            <div className="flex space-x-3 pt-2">
              <button
                onClick={() => setPreviewActive(false)}
                className="flex-1 py-2.5 bg-slate-800 hover:bg-slate-700 text-slate-200 font-semibold rounded-xl transition text-sm"
              >
                Cancel
              </button>
              <button
                onClick={confirmSimplification}
                className="flex-1 py-2.5 bg-cyan-600 hover:bg-cyan-500 text-white font-semibold rounded-xl transition text-sm shadow-lg shadow-cyan-900/40"
              >
                Confirm
              </button>
            </div>
          </div>
        </div>
      )}

      <main className="flex-1 p-6 max-w-5xl mx-auto w-full space-y-6">
        <div className="bg-slate-900 border border-slate-800 rounded-2xl p-6 shadow-xl">
          <h2 className="text-base font-bold text-white mb-4 flex items-center space-x-2">
            <Box className="w-5 h-5 text-cyan-400" />
            <span>Level Editor Objects Simulator</span>
          </h2>
          <div className="grid grid-cols-1 md:grid-cols-3 gap-4">
            {objects.map(obj => (
              <div
                key={obj.id}
                onClick={() => toggleSelect(obj.id)}
                className={`cursor-pointer p-4 rounded-xl border transition-all flex flex-col justify-between ${
                  obj.selected
                    ? 'bg-cyan-950/40 border-cyan-500 ring-2 ring-cyan-500/30'
                    : 'bg-slate-950 border-slate-800 hover:border-slate-700'
                }`}
              >
                <div className="flex items-center justify-between mb-3">
                  <span className="font-bold text-sm text-white">{obj.name}</span>
                  <span className={`text-[10px] px-2 py-0.5 rounded font-mono ${obj.selected ? 'bg-cyan-600 text-white' : 'bg-slate-800 text-slate-400'}`}>
                    {obj.selected ? 'Selected' : 'Unselected'}
                  </span>
                </div>
                <div className="flex items-center space-x-3">
                  <div
                    className="w-10 h-10 rounded-lg border border-white/20 shadow-inner shrink-0"
                    style={{ backgroundColor: `rgb(${obj.primary.red}, ${obj.primary.green}, ${obj.primary.blue})` }}
                  />
                  <div className="text-xs text-slate-400 space-y-0.5 font-mono">
                    <p>Channel ID: <strong className="text-white">{obj.primary.colorID}</strong></p>
                    <p>Safe: <strong className={obj.safe ? 'text-cyan-400' : 'text-amber-400'}>{obj.safe ? 'Yes' : 'No (Skipped)'}</strong></p>
                  </div>
                </div>
              </div>
            ))}
          </div>
        </div>
      </main>
    </div>
  );
}
