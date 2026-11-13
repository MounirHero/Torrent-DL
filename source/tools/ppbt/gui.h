/* PS Play ppbt: the GUI of FGG-PlayPods-GUI is replaced by PS Play's own Bluetooth page; the Bluetooth code calls
 * gui_tick() while it waits or streams - ppbt uses it to read commands and publish its state. */
#ifndef PPBT_GUI_H
#define PPBT_GUI_H
void gui_tick(void);
#endif
