# Coastal Weather Station

A household information display for the family's beach house near Fogland Beach in Tiverton, Rhode Island, useful throughout the year.

## Language

**Dashboard**:
The glanceable information display that presents relevant local conditions without requiring interaction.
_Avoid_: App screen, weather page

**Home Location**:
The beach house's location, which determines the local conditions and forecasts relevant to the **Dashboard**.
_Avoid_: Current location, device location

**Tide Prediction**:
A forecast of tidal water height or the time and height of a high or low tide at a reference station serving the **Home Location**. It is not a live measurement of water level.
_Avoid_: Live tide reading

**Tide Status**:
The predicted phase of the tide (rising, falling, or near a high or low tide) at the **Home Location**, derived from **Tide Predictions**.
_Avoid_: Measured water level
