module "Frontend" api="src/api.co" {
    uses "Support"
    uses "Diagnostics"
    native "c" {
        include-dir "../ThirdParty"
        include-dir "../Runtime/include"
    }
}
