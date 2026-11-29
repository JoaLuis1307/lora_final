import React, { useEffect, useState } from 'react';
import { Alert, Box, Button, MenuItem, TextField, Typography } from '@mui/material';
import { Device, deviceService } from '../services/deviceService';

export default function DeviceControl({ device }: { device: Partial<Device> }) {
  const gateway = device.type?.toLowerCase() === 'gateway';
  const [control, setControl] = useState<any>({});
  const [command, setCommand] = useState('');
  const [value, setValue] = useState('30000');
  const [sending, setSending] = useState(false);
  const [message, setMessage] = useState('');
  const [error, setError] = useState('');
  useEffect(() => {
    let active = true;
    const load = async () => {
      try {
        const data = await deviceService.getControl(device.device_id!);
        if (active) setControl(data);
      } catch (err: any) { if (active) setError(err.message); }
    };
    void load();
    const timer = setInterval(load, 2000);
    return () => { active = false; clearInterval(timer); };
  }, [device.device_id]);
  const options = gateway
    ? [['info', 'Consultar información'], ['stats', 'Consultar estadísticas'], ['status', 'Consultar estado'], ['display', 'Cambiar pantalla OLED']]
    : [['ping', 'Comprobar conexión'], ['request', 'Solicitar medición'], ['interval', 'Cambiar intervalo'], ['reboot', 'Reiniciar nodo']];
  const configuration = control.configuration || {};
  const needsValue = command === 'interval' || command === 'display';
  const numeric = Number(value);
  const validValue = !needsValue || (value.trim() !== '' && Number.isInteger(numeric) &&
    (command === 'interval' ? numeric >= 5000 && numeric <= 3600000 : numeric >= 0 && numeric <= 2));
  const send = async () => {
    setSending(true); setError(''); setMessage('');
    try {
      const result = await deviceService.sendCommand(device.device_id!, command, needsValue ? numeric : undefined);
      setMessage(result.message);
    } catch (err: any) { setError(err.message); }
    finally { setSending(false); }
  };
  const statuses: Record<string, string> = {
    queued: 'En cola', awaiting_ack: 'Esperando confirmación', completed: 'Confirmado por el nodo',
    legacy_ack: 'ACK antiguo sin correlación', rejected: 'Rechazado por el gateway', failed: 'Falló', expired: 'Caducó', cancelled: 'Cancelado',
  };
  return <Box sx={{ display: 'grid', gap: 1.5, mt: 1, p: 2, bgcolor: 'action.hover', borderRadius: 2 }}>
    <Typography variant="subtitle1" sx={{ fontWeight: 700 }}>Control remoto MQTT</Typography>
    <Typography variant="body2" color="text.secondary">
      {gateway ? 'El gateway permite consultar su estado y cambiar la pantalla OLED.' :
        `Intervalo reportado: ${configuration.report_interval_ms === undefined ? 'sin datos' : `${configuration.report_interval_ms / 1000} s`}. El nodo debe estar autorizado en el gateway para recibir comandos.`}
    </Typography>
    {gateway && control.gateway_data && <Typography variant="body2" role="status">
      Estado: {control.gateway_data.status ?? 'sin datos'}. Uptime: {control.gateway_data.uptime ?? '—'} s.
      {' '}WiFi: {control.gateway_data.wifi_rssi ?? '—'} dBm. Paquetes: {control.gateway_data.packets ?? '—'}.
      {' '}Errores CRC: {control.gateway_data.crc_errors ?? '—'}. Nodos: {control.gateway_data.nodes ?? '—'}.
    </Typography>}
    {!gateway && <Typography variant="caption" color="text.secondary">
      {configuration.spreading_factor === undefined ? 'Esperando parámetros de radio del firmware.' :
        `Radio: SF${configuration.spreading_factor}, BW ${configuration.bandwidth_hz / 1000} kHz, CR 4/${configuration.coding_rate}, TX ${configuration.tx_power_dbm} dBm.`}
      {' '}Los sensores, GPS y batería son lecturas. La radio y los sensores se configuran desde el portal local del equipo.
    </Typography>}
    {!gateway && configuration.sleeping === 1 && <Alert severity="info">El nodo duerme entre reportes. El comando espera su próxima ventana de recepción.</Alert>}
    <TextField select label="Acción remota" value={command} onChange={e => { setCommand(e.target.value); setValue(e.target.value === 'display' ? '0' : '30000'); }} fullWidth>
      {options.map(([key, label]) => <MenuItem key={key} value={key}>{label}</MenuItem>)}
    </TextField>
    {needsValue && <TextField label={command === 'interval' ? 'Intervalo en milisegundos' : 'Pantalla: 0 estado, 1 telemetría, 2 señal'}
      type="number" value={value} onChange={e => setValue(e.target.value)} error={!validValue}
      helperText={command === 'interval' ? 'Entre 5000 y 3600000 ms. Se guarda en el nodo al confirmarse.' : 'Valores permitidos: 0, 1 o 2.'}
      slotProps={{ htmlInput: { min: command === 'interval' ? 5000 : 0, max: command === 'interval' ? 3600000 : 2, step: 1 } }} />}
    <Button type="button" variant="outlined" onClick={send}
      disabled={sending || !command || !validValue || !control.mqtt_connected || (!gateway && !device.gateway_id)}>
      {sending ? 'Publicando…' : command === 'reboot' ? 'Reiniciar nodo' : 'Enviar comando'}
    </Button>
    {!control.mqtt_connected && <Typography variant="caption">Sin conexión MQTT.</Typography>}
    {!gateway && !device.gateway_id && <Alert severity="warning">Guarde la asociación con un gateway antes de enviar comandos.</Alert>}
    {message && <Alert severity="info">{message}{gateway ? ' Estos comandos del gateway no generan ACK de ejecución.' : ''}</Alert>}
    {error && <Alert severity="error">{error}</Alert>}
    {!gateway && control.command && <Typography variant="body2" role="status">
      Última respuesta del gateway: {control.command.command} — {statuses[control.command.command_status] || control.command.command_status}
      {control.command.error ? ` (${control.command.error})` : ''}. CID {control.command.cid ?? '—'}.
      {' '}{new Date(control.command.received_at).toLocaleString()}
    </Typography>}
  </Box>;
}
