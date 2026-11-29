const { test } = require('node:test');
const assert = require('node:assert/strict');
const { buildFirmwareCommand, DeviceControlStore, validMqttId } = require('../dist/modules/devices/device-control');
const { devicesService } = require('../dist/modules/devices/devices.service');
const { devicesRoutes } = require('../dist/modules/devices/devices.routes');
const Fastify = require('fastify');

test('firmware command contract and boundaries', () => {
  for (const value of [5000, 3600000]) assert.deepEqual(buildFirmwareCommand({ cmd: 'interval', value }, false), { cmd: 'interval', value });
  for (const value of [4999, 3600001, 1.5, '30000', null]) assert.throws(() => buildFirmwareCommand({ cmd: 'interval', value }, false));
  assert.throws(() => buildFirmwareCommand({ cmd: 'radio' }, false));
  assert.deepEqual(buildFirmwareCommand({ cmd: 'display', value: 2 }, true), { display: 2 });
  assert.deepEqual(buildFirmwareCommand({ cmd: 'info' }, true), { info: 1 });
  assert.throws(() => buildFirmwareCommand({ cmd: 'display', value: -1 }, true));
  assert(!validMqttId('N1/+/command'));
});

test('raw ACK cannot overwrite confirmed command and telemetry preserves wire IDs', () => {
  const store = new DeviceControlStore();
  store.observe('Gateway_01', 'N1', { report_interval_ms: 30000, sleeping: 1 });
  store.observe('Gateway_01', 'N1', { cid: 7, command_status: 'completed' }, true);
  store.observe('Gateway_01', 'N1', { ack: 1, cid: 7, matched: true }, true);
  const state = store.get('gateway_01', 'n1');
  assert.equal(state.node_id, 'N1');
  assert.equal(state.configuration.report_interval_ms, 30000);
  assert.equal(state.command.command_status, 'completed');
  for (let i = 0; i < 300; ++i) store.observe('GW', `N${i}`, {});
  assert.deepEqual(store.get('gateway_01', 'n1'), {});
});

test('HTTP dispatch uses correct node/gateway topics and never invents a gateway', async () => {
  const original = devicesService.getDevices;
  devicesService.getDevices = async () => [
    { device_id: 'n1', gateway_id: 'gateway_01', type: 'Nodo Sensor' },
    { device_id: 'n2', type: 'Nodo Sensor' },
    { device_id: 'gateway_01', type: 'Gateway' },
  ];
  const app = Fastify();
  const sent = [];
  const control = new DeviceControlStore();
  control.observe('gateway_01', 'N1', { report_interval_ms: 5000 });
  app.decorate('mqtt', { control, isConnected: () => true, publishCommand: (...args) => { sent.push(args); return true; } });
  await app.register(devicesRoutes);
  try {
    const send = (id, payload) => app.inject({ method: 'POST', url: `/devices/${id}/command`, payload });
    assert.equal((await send('n1', { cmd: 'interval', value: 5000 })).statusCode, 202);
    assert.deepEqual(sent.pop(), ['gateway_01', 'N1', { cmd: 'interval', value: 5000 }]);
    assert.equal((await send('gateway_01', { cmd: 'display', value: 1 })).statusCode, 202);
    assert.deepEqual(sent.pop(), ['gateway_01', null, { display: 1 }]);
    assert.equal((await send('n2', { cmd: 'ping' })).statusCode, 400);
    assert.equal((await send('n1', { cmd: 'interval', value: 1 })).statusCode, 400);
    assert.equal((await send('missing', { cmd: 'ping' })).statusCode, 404);
    assert.equal((await send('n1', { cmd: 'ping', gateway_id: 'other' })).statusCode, 400);
    assert.equal((await app.inject('/devices/n1/control')).json().configuration.report_interval_ms, 5000);
    assert.equal(sent.length, 0);
  } finally { await app.close(); devicesService.getDevices = original; }
});
