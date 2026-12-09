# Fetch conditions directly from data providers

The beach house display will fetch weather and tide data directly from public APIs rather than depend on a separately hosted backend. This keeps recurring costs and points of failure low, at the expense of handling provider-specific responses and failures in device firmware. Keep each data source independent so one unavailable provider does not prevent other conditions from updating.
