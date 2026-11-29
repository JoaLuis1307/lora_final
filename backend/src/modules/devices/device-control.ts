// Live control state is bounded and deliberately separate from historical measurements.
export const validMqttId = (value: unknown): value is string =>
  typeof value === 'string' && /^[A-Za-z0-9_-]{1,15}$/.test(value);

export function buildFirmwareCommand(body: Record<string, unknown>, gateway: boolean): Record<string, unknown> {
  if (!gateway) {
    if (!['ping', 'request', 'reboot', 'interval'].includes(String(body.cmd))) throw new Error('Comando de nodo no soportado');
    if (body.cmd === 'interval') {
      if (!Number.isInteger(body.value) || Number(body.value) < 5000 || Number(body.value) > 3600000)
        throw new Error('El intervalo debe ser un entero entre 5000 y 3600000 ms');
      return { cmd: body.cmd, value: body.value };
    }
    return { cmd: body.cmd };
  }
  if (body.cmd === 'display' && Number.isInteger(body.value) && Number(body.value) >= 0 && Number(body.value) <= 2)
    return { display: body.value };
  if (['info', 'stats', 'status'].includes(String(body.cmd))) return { [String(body.cmd)]: 1 };
  throw new Error('Comando de gateway no soportado');
}

export class DeviceControlStore {
  private states = new Map<string, Record<string, any>>();
  private key(gateway: string, node: string | null) { return JSON.stringify([gateway.toLowerCase(), node?.toLowerCase() ?? null]); }
  get(gateway: string, node: string | null) { return this.states.get(this.key(gateway, node)) ?? {}; }
  observe(gateway: string, node: string | null, data: Record<string, any>, ack = false) {
    const key = this.key(gateway, node);
    const state: Record<string, any> = { ...this.get(gateway, node), gateway_id: gateway, node_id: node, received_at: new Date().toISOString() };
    if (ack) {
      // The gateway also publishes a raw ACK after the command transition.
      // Keep the transition so an unsolicited/late ACK cannot imply success.
      if (typeof data.command_status === 'string') state.command = { ...data, received_at: state.received_at };
      state.last_ack = data;
    } else if (node === null) {
      state.gateway_data = { ...state.gateway_data, ...data };
    } else {
      const fields = ['report_interval_ms', 'sleeping', 'protocol_version', 'spreading_factor', 'bandwidth_hz', 'coding_rate', 'tx_power_dbm', 'device_uid_high', 'device_uid_low'];
      state.configuration = { ...state.configuration };
      for (const field of fields) if (typeof data[field] === 'number' && Number.isFinite(data[field])) state.configuration[field] = data[field];
      state.telemetry_at = state.received_at;
    }
    this.states.delete(key);
    this.states.set(key, state);
    if (this.states.size > 256) this.states.delete(this.states.keys().next().value!);
    return state;
  }
}
