module "Frontend" api="src/api.co" {
    uses "Diagnostics"
    native "c" {
        include-dir "../../ThirdParty"
    }
}
