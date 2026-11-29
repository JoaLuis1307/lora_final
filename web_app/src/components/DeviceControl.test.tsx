import React from 'react';
import { fireEvent, render, screen, waitFor } from '@testing-library/react';
import DeviceControl from './DeviceControl';
import { deviceService } from '../services/deviceService';

jest.mock('../services/deviceService', () => ({ deviceService: { getControl: jest.fn(), sendCommand: jest.fn() } }));

test('interval control validates input and waits for a node confirmation', async () => {
  (deviceService.getControl as jest.Mock).mockResolvedValue({ mqtt_connected: true, configuration: { report_interval_ms: 30000 } });
  (deviceService.sendCommand as jest.Mock).mockResolvedValue({ message: 'Comando publicado. Espere la confirmación.' });
  render(<DeviceControl device={{ device_id: 'N1', type: 'Nodo Sensor', gateway_id: 'gateway_01' }} />);
  await screen.findByText(/Intervalo reportado: 30 s/);
  fireEvent.mouseDown(screen.getByRole('combobox', { name: 'Acción remota' }));
  fireEvent.click(await screen.findByRole('option', { name: 'Cambiar intervalo' }));
  const input = screen.getByLabelText('Intervalo en milisegundos');
  fireEvent.change(input, { target: { value: '4999' } });
  expect(screen.getByRole('button', { name: 'Enviar comando' })).toBeDisabled();
  fireEvent.change(input, { target: { value: '5000' } });
  fireEvent.click(screen.getByRole('button', { name: 'Enviar comando' }));
  await waitFor(() => expect(deviceService.sendCommand).toHaveBeenCalledWith('N1', 'interval', 5000));
  expect(await screen.findByText('Comando publicado. Espere la confirmación.')).toBeInTheDocument();
  expect(screen.queryByText(/Confirmado por el nodo/)).not.toBeInTheDocument();
});
