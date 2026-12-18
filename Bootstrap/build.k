project "Bootstrap" version="0.1.0" {
    bootstrap-seed "build/self-host/Bootstrap"
    include "Backend"
    include "Runtime"
    include "Diagnostics"
    include "Frontend"
    target "executable" entry="Frontend/src/main.co" {
        uses "Backend"
    }
    target "library" name="backend" module="Backend"
}
