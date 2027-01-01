project "cloth" version="0.1.10" {
    bootstrap-seed "build/self-host/Bootstrap"
    include "Backend"
    include "Diagnostics"
    include "Frontend"
    include "Support"
    target "executable" entry="Frontend/src/main.co" {
        uses "Backend"
    }
    target "library" name="backend" module="Backend"
}
