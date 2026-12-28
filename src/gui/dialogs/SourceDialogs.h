/// @file SourceDialogs.h
/// Windows that edit a source and its account.
#pragma once

#include "core/SecretStore.h"
#include "core/Source.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>

namespace mse {

/// Creates or modifies a source of the user.
class SourceDialog final : public QDialog
{
    Q_OBJECT

public:
    /// A null `source` creates a new one.
    explicit SourceDialog(const Source* source, QWidget* parent = nullptr);

    [[nodiscard]] Source source() const;
    void accept() override;

private:
    Source m_source;
    bool m_isNew;
    QLineEdit* m_name;
    QLineEdit* m_url;
    QLineEdit* m_description;
    QComboBox* m_group;
    QComboBox* m_kind;
    QComboBox* m_auth;
    QComboBox* m_rights;
    QList<QCheckBox*> m_categories;
    QSpinBox* m_priority;
    QSpinBox* m_timeout;
    QCheckBox* m_local;
    QPlainTextEdit* m_options;
    QLabel* m_problem;
};

/// Asks for a user name and a password, or for an API key.
class AccountDialog final : public QDialog
{
    Q_OBJECT

public:
    AccountDialog(const QString& name, bool withUser, const Credentials& current, bool persistent, QWidget* parent = nullptr);

    [[nodiscard]] Credentials credentials() const;

private:
    QLineEdit* m_user;
    QLineEdit* m_password;
};

} // namespace mse
