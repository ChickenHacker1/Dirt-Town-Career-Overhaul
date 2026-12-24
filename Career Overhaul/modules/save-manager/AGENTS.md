# Save Manager

Apply the workspace versioning convention. Project iteration 0.2.132 introduced Save Manager 0.1.1. Keep this module's manifest, runtime, README, changelog and ZIP version synchronized. Project iteration 0.2.137 paired Save Manager 0.1.2 with Dynamic Missions 0.1.75. Follow the workspace AGENTS.md for the current project iteration.

Use the matching SDK and disposable test directories. Run tests\run.cmd before package.py. Run tests\run-missions.cmd after building the mission DLL for paired releases. Never install mock loaders from build. Keep the migration test configuration separate from older gameplay save writers.
