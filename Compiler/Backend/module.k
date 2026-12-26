module "Backend" api="src/api.co" {
    uses "Support"
    uses "Diagnostics"
    uses "Frontend"
    native "c" {
        include-dir "../Support/include"
    }
}
