<script setup lang="ts">
import { ref, reactive, computed, watch } from 'vue';
import { api } from '../api';

interface DaliDevice {
  long_address: string;
  short_address: number;
  dt?: number | null;
  min?: number;
  max?: number;
  on_level?: number;
  fail_level?: number;
}

interface DeviceParams {
  fade_time?: number;
  fade_rate?: number;
  min_level?: number;
  max_level?: number;
  power_on_level?: number;
  system_failure_level?: number;
  supports_tc?: boolean;
  supports_rgb?: boolean;
  min_mireds?: number;
  max_mireds?: number;
}

const props = defineProps<{ device: DaliDevice | null }>();
const emit = defineEmits<{ (e: 'close'): void }>();

const reading  = ref(false);
const saving   = ref(false);
const toast    = ref<{ msg: string; ok: boolean } | null>(null);
const activeTab = ref<'general' | 'dt8'>('general');

const params = reactive<DeviceParams>({});
const original = reactive<DeviceParams>({});

const isDT8 = computed(() => props.device?.dt === 8);

// Fade time lookup table: code → approximate fade duration
const fadeTimeLabels: Record<number, string> = {
  0: '0 (no fade)', 1: '0.7 s', 2: '1.0 s', 3: '1.4 s', 4: '2.0 s',
  5: '2.8 s', 6: '4.0 s', 7: '5.7 s', 8: '8.0 s', 9: '11.3 s',
  10: '16.0 s', 11: '22.6 s', 12: '32.0 s', 13: '45.3 s', 14: '64.0 s', 15: '90.5 s',
};
const fadeRateLabels: Record<number, string> = {
  0: '0 (no fade)', 1: '358 steps/s', 2: '253 steps/s', 3: '179 steps/s', 4: '127 steps/s',
  5: '89.4 steps/s', 6: '63.3 steps/s', 7: '44.7 steps/s', 8: '31.6 steps/s', 9: '22.4 steps/s',
  10: '15.8 steps/s', 11: '11.2 steps/s', 12: '7.9 steps/s', 13: '5.6 steps/s',
  14: '4.0 steps/s', 15: '2.8 steps/s',
};

// Reset tab to General whenever the device changes
watch(() => props.device, () => { activeTab.value = 'general'; });

const showToast = (msg: string, ok: boolean) => {
  toast.value = { msg, ok };
  setTimeout(() => { toast.value = null; }, 3500);
};

const readParams = async () => {
  if (!props.device) return;
  reading.value = true;
  toast.value = null;
  try {
    const res = await api.getDaliDeviceParams(props.device.long_address);
    const d: DeviceParams = res.data;
    Object.assign(params, d);
    Object.assign(original, d);
    showToast('Parameters read from device.', true);
  } catch {
    showToast('Failed to read parameters from device.', false);
  } finally {
    reading.value = false;
  }
};

const saveParams = async () => {
  if (!props.device) return;
  saving.value = true;
  toast.value = null;

  // Only send fields that have changed
  const changed: Record<string, number> = {};
  const fields = ['fade_time', 'fade_rate', 'min_level', 'max_level', 'power_on_level', 'system_failure_level'] as const;
  for (const f of fields) {
    if (params[f] !== undefined && params[f] !== original[f]) {
      changed[f] = params[f] as number;
    }
  }

  if (Object.keys(changed).length === 0) {
    showToast('No changes to save.', true);
    saving.value = false;
    return;
  }

  try {
    const res = await api.saveDaliDeviceParams(props.device.long_address, changed);
    if (res.data?.status === 'ok') {
      Object.assign(original, params);
      showToast('Parameters saved to device.', true);
    } else {
      showToast(res.data?.message ?? 'Some parameters could not be saved.', false);
    }
  } catch {
    showToast('Failed to save parameters to device.', false);
  } finally {
    saving.value = false;
  }
};

const nonDimmable = computed(() =>
  params.min_level !== undefined &&
  params.max_level !== undefined &&
  params.min_level === params.max_level
);
</script>

<template>
  <div v-if="device" class="modal-backdrop" @click.self="emit('close')">
    <div class="modal-box">
      <!-- Header -->
      <div class="modal-header">
        <strong>Device Parameters — SA {{ device.short_address }}</strong>
        <small class="addr-label">{{ device.long_address }}</small>
        <button class="close-btn outline secondary" @click="emit('close')">✕</button>
      </div>

      <!-- Tabs -->
      <div class="tabs" v-if="isDT8">
        <button class="tab-button" :class="{ active: activeTab === 'general' }" @click="activeTab = 'general'">General</button>
        <button class="tab-button" :class="{ active: activeTab === 'dt8' }" @click="activeTab = 'dt8'">DT8 Color</button>
      </div>

      <!-- Toast notification -->
      <div v-if="toast" :class="['toast', toast.ok ? 'toast-ok' : 'toast-err']">
        {{ toast.msg }}
      </div>

      <!-- ── General Tab ── -->
      <div v-if="activeTab === 'general'">
        <div v-if="nonDimmable" class="info-note">
          ⚠ Min level equals max level — this device may not support dimming.
          Parameters are still stored in the device register.
        </div>

        <div class="param-grid">
          <!-- Fade Time -->
          <label>Fade Time</label>
          <div>
            <select v-model.number="params.fade_time" :disabled="params.fade_time === undefined">
              <option v-for="n in 16" :key="n-1" :value="n-1">{{ n-1 }} — {{ fadeTimeLabels[n-1] }}</option>
            </select>
            <small v-if="params.fade_time === undefined" class="muted">Click Read first</small>
          </div>

          <!-- Fade Rate -->
          <label>Fade Rate</label>
          <div>
            <select v-model.number="params.fade_rate" :disabled="params.fade_rate === undefined">
              <option v-for="n in 16" :key="n-1" :value="n-1">{{ n-1 }} — {{ fadeRateLabels[n-1] }}</option>
            </select>
            <small v-if="params.fade_rate === undefined" class="muted">Click Read first</small>
          </div>

          <!-- Min Level -->
          <label>Min Level <small>(0–254)</small></label>
          <input type="number" min="0" max="254" v-model.number="params.min_level"
                 :placeholder="params.min_level === undefined ? 'Click Read first' : ''" />

          <!-- Max Level -->
          <label>Max Level <small>(0–254)</small></label>
          <input type="number" min="0" max="254" v-model.number="params.max_level"
                 :placeholder="params.max_level === undefined ? 'Click Read first' : ''" />

          <!-- Power-on Level -->
          <label>Power-On Level <small>(0–255, 255=last)</small></label>
          <input type="number" min="0" max="255" v-model.number="params.power_on_level"
                 :placeholder="params.power_on_level === undefined ? 'Click Read first' : ''" />

          <!-- System Failure Level -->
          <label>System Failure Level <small>(0–255, 255=last)</small></label>
          <input type="number" min="0" max="255" v-model.number="params.system_failure_level"
                 :placeholder="params.system_failure_level === undefined ? 'Click Read first' : ''" />
        </div>
      </div>

      <!-- ── DT8 Color Tab ── -->
      <div v-if="activeTab === 'dt8' && isDT8">
        <div v-if="params.supports_tc === undefined && params.supports_rgb === undefined" class="info-note">
          Click <strong>Read</strong> to query color capabilities from the device.
        </div>

        <!-- Tunable White -->
        <div v-if="params.supports_tc">
          <h4>Tunable White (Tc)</h4>
          <div class="param-grid">
            <label>Min Mireds (Tcoolest)</label>
            <span>{{ params.min_mireds !== undefined ? params.min_mireds : '—' }}</span>
            <label>Max Mireds (Twarmest)</label>
            <span>{{ params.max_mireds !== undefined ? params.max_mireds : '—' }}</span>
          </div>
          <small class="muted">Color temperature range is hardware-defined and read-only.</small>
        </div>

        <!-- RGB -->
        <div v-if="params.supports_rgb">
          <h4>RGB</h4>
          <p class="muted">RGB primary gain configuration is available via the MQTT
            <code>light/{addr}/set</code> topic using <code>color</code> fields.</p>
        </div>

        <!-- Neither -->
        <div v-if="params.supports_tc === false && params.supports_rgb === false" class="info-note">
          This DT8 device reports no supported color capabilities.
        </div>
      </div>

      <!-- Footer buttons -->
      <div class="modal-footer">
        <button class="outline secondary" @click="readParams" :aria-busy="reading" :disabled="reading || saving">
          Read from Device
        </button>
        <button @click="saveParams" :aria-busy="saving" :disabled="reading || saving">
          Save to Device
        </button>
      </div>
    </div>
  </div>
</template>

<style scoped>
.modal-backdrop {
  position: fixed;
  inset: 0;
  background: rgba(0, 0, 0, 0.55);
  display: flex;
  align-items: center;
  justify-content: center;
  z-index: 1000;
}
.modal-box {
  background: var(--pico-background-color);
  border: 1px solid var(--pico-muted-border-color);
  border-radius: 8px;
  padding: 1.5rem;
  width: min(520px, 95vw);
  max-height: 90vh;
  overflow-y: auto;
  display: flex;
  flex-direction: column;
  gap: 1rem;
}
.modal-header {
  display: flex;
  align-items: baseline;
  gap: 0.75rem;
}
.modal-header strong { flex: 1; font-size: 1.05rem; }
.addr-label { font-family: monospace; color: var(--pico-muted-color); }
.close-btn {
  padding: 0.15rem 0.6rem;
  font-size: 0.9rem;
  width: auto;
  border-radius: 4px;
}
.tabs {
  display: flex;
  gap: 0.75rem;
  border-bottom: 1px solid var(--pico-muted-border-color);
}
.tab-button {
  background: none;
  border: none;
  border-bottom: 3px solid transparent;
  padding: 0.4rem 0.9rem;
  cursor: pointer;
  color: var(--pico-muted-color);
  font-weight: bold;
  border-radius: 0;
}
.tab-button.active {
  border-bottom-color: var(--pico-primary);
  color: var(--pico-primary);
}
.param-grid {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 0.5rem 1rem;
  align-items: center;
}
.param-grid label { font-size: 0.9rem; }
.param-grid input,
.param-grid select { margin-bottom: 0; }
.modal-footer {
  display: flex;
  justify-content: flex-end;
  gap: 0.75rem;
  margin-top: 0.5rem;
}
.modal-footer button { width: auto; }
.info-note {
  background: var(--pico-secondary-background);
  border-left: 3px solid var(--pico-primary);
  padding: 0.5rem 0.75rem;
  border-radius: 4px;
  font-size: 0.875rem;
}
.toast {
  padding: 0.5rem 0.75rem;
  border-radius: 4px;
  font-size: 0.875rem;
  font-weight: bold;
}
.toast-ok  { color: var(--pico-primary); background: var(--pico-secondary-background); }
.toast-err { color: var(--pico-color-red-500); background: var(--pico-secondary-background); }
.muted { color: var(--pico-muted-color); font-size: 0.8rem; }
h4 { margin: 0.5rem 0 0.25rem; font-size: 1rem; }
</style>
