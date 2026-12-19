import SwiftUI

/// One piece of open-source software in the app, from Resources/licenses.json
/// (written by ios/scripts/sync-licenses.mjs from the licence files beside the code).
struct LicensedComponent: Decodable, Identifiable {
    let name: String
    let license: String
    let url: String
    let about: String
    let text: String
    var id: String { name }

    static let all: [LicensedComponent] = {
        guard let url = Bundle.main.url(forResource: "licenses", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let list = try? JSONDecoder().decode([LicensedComponent].self, from: data) else { return [] }
        return list
    }()
}

/// Settings > Open-source licences: the software the app is built on, each with its licence in full.
struct LicensesView: View {
    var body: some View {
        List {
            Section {
                ForEach(LicensedComponent.all) { component in
                    NavigationLink(value: component.name) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(component.name)
                            Text(component.license).font(.footnote).foregroundStyle(.secondary)
                        }
                    }
                }
            } footer: {
                Text("TemenCAD is built on this open-source software. Thank you to everyone who wrote it.")
            }
        }
        .navigationTitle("Open-Source Licences")
        .navigationBarTitleDisplayMode(.inline)
    }
}

struct LicenseDetailView: View {
    let component: LicensedComponent

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                Text(component.about)
                if let link = URL(string: component.url) {
                    Link(component.url, destination: link).font(.footnote)
                }
                Divider()
                Text(component.text)
                    .font(.system(.footnote, design: .monospaced))
                    .textSelection(.enabled)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding()
        }
        .navigationTitle(component.name)
        .navigationBarTitleDisplayMode(.inline)
    }
}
