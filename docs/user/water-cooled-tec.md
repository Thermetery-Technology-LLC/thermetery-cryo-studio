# Water-cooled thermoelectric modules

Open `water-cooled-tec.cryostud.json` from the Windows release folder to try a 20 W die on a serpentine waterblock. Its transient profile steps to 25 W after one second.

1. In **Simulation setup**, select **Uniform/manual**. Under **Channels**, enable **Single-phase (waterblock)** and set the water inlet temperature, pressure, mass flow and both ports.
2. In **Loads**, set the die's power to its cold-side heat load. Enable **TEC stage** and enter the module datasheet values and drive current. The die rectangle also defines the module's footprint on the plate.
3. Choose **Run plate** and open **Plate results**. **Cold-side die load** and **Electrical power** add up to **Heat to plate**. **Heat to coolant** shows what the flowing water picks up. Heat can also leave through other cooled surfaces.

For example, if the die dissipates 20 W, enter 20 W. The solver calculates the module's electrical input and hot-side heat as the water and copper temperatures settle. The plate summary CSV records both face temperatures and the three powers per module.

For a transient, choose a plate material with density and specific heat, then assign the power profile to the die. The solver holds the inlet and flow fixed and recalculates the module and water at each solid time step. The plate stores heat. The model omits water residence time and module thermal mass. The transient CSV records electrical watts, water enthalpy gain and the change in stored solid energy.
