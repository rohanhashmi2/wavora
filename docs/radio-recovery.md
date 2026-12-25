# Radio errors and recovery

The controller reports the RadioLib error number and, if its one cleanup attempt also fails, that error number separately. Serial remains responsive after the call returns; the menu still works when transmission is unavailable. Successful command text is unchanged. The Serial parser itself is still blocking.

- **Sent:** the firmware completed the command pulse sequence and RadioLib reported standby. This is not a lamp acknowledgment.
- **Failed before emission:** initial standby, frequency selection, or direct-TX setup failed before the firmware generated command pulses. No command was replayed. A successful cleanup leaves the radio available for a new explicit command.
- **Uncertain:** the pulse sequence ran, but the first final standby failed. A lamp may already have responded. Even if cleanup succeeds, the original outcome stays uncertain. Do not automatically retry, especially for relative controls.
- **Unavailable:** initialization was incomplete or standby could not be established during cleanup. The fault is latched. New sends are blocked without further RadioLib calls; the owner must power-cycle the controller and CC1101. Startup only initializes the radio; it does not replay a command.

On a TX failure, cleanup requests standby once. If pulses ran, the firmware already holds GDO0 low; it restores input mode after successful cleanup or leaves the pin driven low if standby is still unconfirmed. Before any pulses, the MCU has not driven the pin for that command, so cleanup does not force it into output mode. On a failed `begin()`, the MCU releases GDO0 and does not issue further RadioLib operations against a radio that may not be initialized. A later initialization step failing gets one standby attempt, but initialization still latches unavailable. This is a bounded software response, not proof of RF silence if SPI or the radio itself fails.

## LED strip cycle

Preparing a command does not change the preset index. A successful send commits the next preset or the existing reset to 2700 K; a pre-emission failure leaves the index alone. An uncertain cycle or reset makes the index unknown. While unknown, `tt` and `at` are rejected before any transmission. Invalid or unsupported commands likewise send nothing.

If the radio is available, explicitly send `tw`, `tc`, or `tn` to re-establish the software cycle. These are the existing warmer, cooler, or night commands and **do change the lamp if it responds**. If the requested command succeeds at the transmitter, the next cycle starts at 2700 K, followed by 4000 K and 6500 K. A failed reset does not clear an unknown index, and there is no hidden synchronization command. A power cycle also resets the volatile index to its startup value, not the physical lamp state.

Group sends report each attempted command in order. A radio error stops the group without undoing completed sends or attempting the remaining lamps.
